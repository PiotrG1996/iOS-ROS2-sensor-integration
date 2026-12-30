#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "sensor_msgs/msg/compressed_image.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "sensor_msgs/msg/imu.hpp"
#include "sensor_msgs/msg/nav_sat_fix.hpp"
#include "sensor_msgs/msg/point_cloud2.hpp"
#include "sensor_msgs/msg/point_field.hpp"
#include "geometry_msgs/msg/point_stamped.hpp"
#include "geometry_msgs/msg/pose_stamped.hpp"

using namespace std::chrono_literals;

namespace {

std::vector<uint8_t> decode_base64(const std::string& input)
{
  static const std::array<int, 256> kTable = []() {
    std::array<int, 256> table{};
    table.fill(-1);
    for (int i = 0; i < 26; ++i) {
      table[static_cast<unsigned char>('A' + i)] = i;
      table[static_cast<unsigned char>('a' + i)] = 26 + i;
    }
    for (int i = 0; i < 10; ++i) {
      table[static_cast<unsigned char>('0' + i)] = 52 + i;
    }
    table[static_cast<unsigned char>('+')] = 62;
    table[static_cast<unsigned char>('/')] = 63;
    return table;
  }();

  std::vector<uint8_t> output;
  output.reserve(input.size() * 3 / 4);

  uint32_t buffer = 0;
  int bits = 0;
  for (unsigned char c : input) {
    if (c == '=') break;
    const int value = kTable[c];
    if (value < 0) continue;
    buffer = (buffer << 6) | static_cast<uint32_t>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      output.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFFu));
    }
  }
  return output;
}

const std::vector<uint8_t>& demo_png_bytes()
{
  static const std::vector<uint8_t> bytes = decode_base64(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVQIHWP4//8/AwAI/AL+X9CwAAAAAElFTkSuQmCC");
  return bytes;
}

float depth_mm_at(int x, int y, int width, int height)
{
  const float nx = (static_cast<float>(x) - (width - 1) * 0.5f) / ((width - 1) * 0.5f);
  const float ny = (static_cast<float>(y) - (height - 1) * 0.5f) / ((height - 1) * 0.5f);
  const float radial = std::sqrt(nx * nx + ny * ny);
  const float object_bump = std::exp(-3.5f * radial * radial);
  const float distance_mm = 1400.0f - 550.0f * object_bump + 200.0f * std::clamp(nx, -1.0f, 1.0f);
  return std::clamp(distance_mm, 450.0f, 2500.0f);
}

}  // namespace

class IphoneSimulator : public rclcpp::Node
{
public:
  IphoneSimulator()
  : Node("iphone_simulator")
  {
    color_pub_ = this->create_publisher<sensor_msgs::msg::CompressedImage>("/color_image/compressed", 1);
    depth_pub_ = this->create_publisher<sensor_msgs::msg::Image>("/depth_image", 1);
    pc_pub_ = this->create_publisher<sensor_msgs::msg::PointCloud2>("/pointcloud", 1);
    imu_pub_ = this->create_publisher<sensor_msgs::msg::Imu>("/imu/data", 10);
    gps_pub_ = this->create_publisher<sensor_msgs::msg::NavSatFix>("/gps/fix", 10);
    gps_point_pub_ = this->create_publisher<geometry_msgs::msg::PointStamped>("/gps/point", 10);
    imu_pose_pub_ = this->create_publisher<geometry_msgs::msg::PoseStamped>("/imu/orientation", 10);

    timer_ = this->create_wall_timer(100ms, std::bind(&IphoneSimulator::publish_loop, this));
  }

private:
  void publish_loop()
  {
    const auto now = this->now();

    sensor_msgs::msg::CompressedImage color;
    color.header.stamp = now;
    color.header.frame_id = "camera_link";
    color.format = "png";
    color.data = demo_png_bytes();
    color_pub_->publish(color);

    sensor_msgs::msg::Image depth;
    depth.header.stamp = now;
    depth.header.frame_id = "camera_depth";
    depth.height = 48;
    depth.width = 64;
    depth.encoding = "mono16";
    depth.is_bigendian = false;
    depth.step = depth.width * 2;
    depth.data.resize(depth.height * depth.step);
    auto* depth_pixels = reinterpret_cast<uint16_t*>(depth.data.data());
    for (uint32_t y = 0; y < depth.height; ++y) {
      for (uint32_t x = 0; x < depth.width; ++x) {
        depth_pixels[y * depth.width + x] = static_cast<uint16_t>(depth_mm_at(x, y, depth.width, depth.height));
      }
    }
    depth_pub_->publish(depth);

    sensor_msgs::msg::PointCloud2 pc;
    pc.header.stamp = now;
    pc.header.frame_id = "camera_depth";
    pc.height = 6;
    pc.width = 8;
    sensor_msgs::msg::PointField pf;
    pf.name = "x"; pf.offset = 0; pf.datatype = sensor_msgs::msg::PointField::FLOAT32; pf.count = 1;
    pc.fields = {pf, pf, pf};
    pc.fields[0].name = "x"; pc.fields[0].offset = 0;
    pc.fields[1].name = "y"; pc.fields[1].offset = 4;
    pc.fields[2].name = "z"; pc.fields[2].offset = 8;
    pc.is_bigendian = false;
    pc.point_step = 12;
    pc.row_step = pc.point_step * pc.width;
    pc.is_dense = true;
    pc.data.resize(pc.row_step * pc.height);

    const float fx = 60.0f;
    const float fy = 60.0f;
    const float cx = (pc.width - 1) * 0.5f;
    const float cy = (pc.height - 1) * 0.5f;
    for (uint32_t v = 0; v < pc.height; ++v) {
      for (uint32_t u = 0; u < pc.width; ++u) {
        const uint32_t sample_x = static_cast<uint32_t>((u + 0.5f) * depth.width / pc.width);
        const uint32_t sample_y = static_cast<uint32_t>((v + 0.5f) * depth.height / pc.height);
        const float z = depth_mm_at(static_cast<int>(sample_x), static_cast<int>(sample_y), depth.width, depth.height) / 1000.0f;
        const float x = (static_cast<float>(u) - cx) / fx * z;
        const float y = (static_cast<float>(v) - cy) / fy * z;
        const uint32_t index = (v * pc.width + u) * pc.point_step;
        std::memcpy(&pc.data[index + 0], &x, sizeof(float));
        std::memcpy(&pc.data[index + 4], &y, sizeof(float));
        std::memcpy(&pc.data[index + 8], &z, sizeof(float));
      }
    }
    pc_pub_->publish(pc);

    sensor_msgs::msg::Imu imu;
    imu.header.stamp = now;
    imu.header.frame_id = "imu_link";
    imu.orientation.w = 1.0;
    imu.angular_velocity.x = 0.0;
    imu.angular_velocity.y = 0.0;
    imu.angular_velocity.z = 0.0;
    imu.linear_acceleration.x = 0.0;
    imu.linear_acceleration.y = 0.0;
    imu.linear_acceleration.z = 0.0;
    imu_pub_->publish(imu);

    geometry_msgs::msg::PoseStamped imu_pose;
    imu_pose.header.stamp = now;
    imu_pose.header.frame_id = "imu_link";
    imu_pose.pose.position.x = 0.0;
    imu_pose.pose.position.y = 0.0;
    imu_pose.pose.position.z = 0.0;
    imu_pose.pose.orientation = imu.orientation;
    imu_pose_pub_->publish(imu_pose);

    sensor_msgs::msg::NavSatFix fix;
    fix.header.stamp = now;
    fix.header.frame_id = "gps_link";
    fix.latitude = 0.0;
    fix.longitude = 0.0;
    fix.altitude = 0.0;
    gps_pub_->publish(fix);

    geometry_msgs::msg::PointStamped gps_point;
    gps_point.header.stamp = now;
    gps_point.header.frame_id = "base_link";
    gps_point.point.x = 0.0;
    gps_point.point.y = 0.0;
    gps_point.point.z = 0.0;
    gps_point_pub_->publish(gps_point);
  }

  rclcpp::Publisher<sensor_msgs::msg::CompressedImage>::SharedPtr color_pub_;
  rclcpp::Publisher<sensor_msgs::msg::Image>::SharedPtr depth_pub_;
  rclcpp::Publisher<sensor_msgs::msg::PointCloud2>::SharedPtr pc_pub_;
  rclcpp::Publisher<sensor_msgs::msg::Imu>::SharedPtr imu_pub_;
  rclcpp::Publisher<sensor_msgs::msg::NavSatFix>::SharedPtr gps_pub_;
  rclcpp::Publisher<geometry_msgs::msg::PointStamped>::SharedPtr gps_point_pub_;
  rclcpp::Publisher<geometry_msgs::msg::PoseStamped>::SharedPtr imu_pose_pub_;
  rclcpp::TimerBase::SharedPtr timer_;
};

int main(int argc, char** argv)
{
  rclcpp::init(argc, argv);
  rclcpp::spin(std::make_shared<IphoneSimulator>());
  rclcpp::shutdown();
  return 0;
}
