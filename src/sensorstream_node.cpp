#include <atomic>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include <rclcpp/rclcpp.hpp>
#include <geometry_msgs/msg/point_stamped.hpp>
#include <geometry_msgs/msg/pose_stamped.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <sensor_msgs/msg/imu.hpp>
#include <sensor_msgs/msg/nav_sat_fix.hpp>
#include <sensor_msgs/msg/nav_sat_status.hpp>
#include <sensor_msgs/msg/point_cloud2.hpp>
#include <sensor_msgs/msg/point_field.hpp>
#include <std_msgs/msg/string.hpp>

#include "sensorstream_driver/banner.hpp"
#include "sensorstream_driver/protocol_handler.hpp"

namespace sensorstream {

// -------------------------
// Single-slot queue (keep-latest semantics)
// -------------------------

template <typename T>
class LatestQueue {
public:
  void push(T item) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      item_ = std::move(item);
    }
    cv_.notify_one();
  }

  std::optional<T> pop(const std::atomic<bool>& stop) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(100),
                 [&] { return item_.has_value() || stop.load(); });
    if (!item_.has_value()) return std::nullopt;
    std::optional<T> result = std::move(item_);
    item_.reset();
    return result;
  }

private:
  std::mutex mutex_;
  std::condition_variable cv_;
  std::optional<T> item_;
};

// -------------------------
// ROS 2 node
// -------------------------

class SensorStreamNode : public rclcpp::Node {
public:
  SensorStreamNode() : Node("sensorstream_driver") {
    declare_parameter("wifi_port", 5678);
    declare_parameter("usb_port",  2345);
    declare_parameter("mode_file", std::string("/tmp/sensorstream_driver_mode.txt"));

    rclcpp::QoS camera_qos(rclcpp::KeepLast(5));
    camera_qos.best_effort();

    rclcpp::QoS pointcloud_qos(rclcpp::KeepLast(10));
    pointcloud_qos.reliable();

    color_pub_ = create_publisher<sensor_msgs::msg::CompressedImage>(
      "color_image/compressed", camera_qos);
    depth_pub_ = create_publisher<sensor_msgs::msg::Image>(
      "depth_image", rclcpp::QoS(10));
    imu_pub_   = create_publisher<sensor_msgs::msg::Imu>(
      "imu/data", rclcpp::QoS(10));
    imu_pose_pub_ = create_publisher<geometry_msgs::msg::PoseStamped>(
      "imu/orientation", rclcpp::QoS(10));
    gps_pub_   = create_publisher<sensor_msgs::msg::NavSatFix>(
      "gps/fix", rclcpp::QoS(10));
    gps_point_pub_ = create_publisher<geometry_msgs::msg::PointStamped>(
      "gps/point", rclcpp::QoS(10));
    pcl_pub_   = create_publisher<sensor_msgs::msg::PointCloud2>(
      "pointcloud", pointcloud_qos);
    mode_pub_   = create_publisher<std_msgs::msg::String>(
      "mode", rclcpp::QoS(1).transient_local().reliable());

    stop_.store(false);
    publish_mode("waiting_for_iphone");

    camera_worker_ = std::thread([this] { camera_loop();     });
    depth_worker_  = std::thread([this] { depth_loop();      });
    imu_worker_    = std::thread([this] { imu_loop();        });
    gps_worker_    = std::thread([this] { gps_loop();        });
    pcl_worker_    = std::thread([this] { pointcloud_loop(); });
  }

  ~SensorStreamNode() {
    stop_.store(true);
    if (camera_worker_.joinable()) camera_worker_.join();
    if (depth_worker_.joinable())  depth_worker_.join();
    if (imu_worker_.joinable())    imu_worker_.join();
    if (gps_worker_.joinable())    gps_worker_.join();
    if (pcl_worker_.joinable())    pcl_worker_.join();
  }

  int wifi_port() const { return get_parameter("wifi_port").as_int(); }
  int usb_port()  const { return get_parameter("usb_port").as_int();  }
  std::string mode_file() const { return get_parameter("mode_file").as_string(); }

  void enqueue_camera(CameraFrame frame)         { camera_q_.push(std::move(frame)); }
  void enqueue_depth(DepthFrame frame)           { depth_q_.push(std::move(frame));  }
  void enqueue_imu(sensor::IMUData imu)          { imu_q_.push(std::move(imu));      }
  void enqueue_gps(sensor::NavSatFix gps)        { gps_q_.push(std::move(gps));      }
  void enqueue_pointcloud(sensor::PointCloud2 pc){ pcl_q_.push(std::move(pc));       }
  void publish_mode(const std::string& mode) {
    auto msg = std::make_unique<std_msgs::msg::String>();
    msg->data = mode;
    mode_pub_->publish(std::move(msg));
    write_mode_file(mode);
    RCLCPP_INFO_THROTTLE(get_logger(), *get_clock(), 10000,
                         "SensorStream mode: %s", mode.c_str());
  }

private:
  void write_mode_file(const std::string& mode) {
    const std::string path = mode_file();
    if (path.empty()) {
      return;
    }

    const std::filesystem::path target(path);
    const std::filesystem::path temp = target.string() + ".tmp";

    std::lock_guard<std::mutex> lock(mode_mutex_);
    {
      std::ofstream out(temp, std::ios::trunc);
      if (!out.is_open()) {
        RCLCPP_WARN(get_logger(), "Failed to write mode file '%s'", path.c_str());
        return;
      }
      out << mode << '\n';
    }

    std::error_code ec;
    std::filesystem::rename(temp, target, ec);
    if (ec) {
      std::filesystem::remove(target, ec);
      ec.clear();
      std::filesystem::rename(temp, target, ec);
    }
    if (ec) {
      RCLCPP_WARN(get_logger(), "Failed to update mode file '%s': %s", path.c_str(), ec.message().c_str());
    }
  }

  std::string frame_id_or_default(const std::string& frame_id,
                                  const char* fallback,
                                  const char* source) {
    if (!frame_id.empty()) {
      return frame_id;
    }

    RCLCPP_WARN_THROTTLE(
      get_logger(), *get_clock(), 10000,
      "%s frame_id is empty; using fallback frame '%s'", source, fallback);
    return fallback;
  }

  rclcpp::Publisher<sensor_msgs::msg::CompressedImage>::SharedPtr color_pub_;
  rclcpp::Publisher<sensor_msgs::msg::Image>::SharedPtr           depth_pub_;
  rclcpp::Publisher<sensor_msgs::msg::Imu>::SharedPtr             imu_pub_;
  rclcpp::Publisher<geometry_msgs::msg::PoseStamped>::SharedPtr   imu_pose_pub_;
  rclcpp::Publisher<sensor_msgs::msg::NavSatFix>::SharedPtr       gps_pub_;
  rclcpp::Publisher<geometry_msgs::msg::PointStamped>::SharedPtr  gps_point_pub_;
  rclcpp::Publisher<sensor_msgs::msg::PointCloud2>::SharedPtr     pcl_pub_;
  rclcpp::Publisher<std_msgs::msg::String>::SharedPtr             mode_pub_;

  LatestQueue<CameraFrame>        camera_q_;
  LatestQueue<DepthFrame>         depth_q_;
  LatestQueue<sensor::IMUData>    imu_q_;
  LatestQueue<sensor::NavSatFix>  gps_q_;
  LatestQueue<sensor::PointCloud2> pcl_q_;

  std::atomic<bool> stop_;
  std::thread camera_worker_;
  std::thread depth_worker_;
  std::thread imu_worker_;
  std::thread gps_worker_;
  std::thread pcl_worker_;

  std::optional<std::pair<double, double>> gps_origin_;
  std::mutex mode_mutex_;

  static builtin_interfaces::msg::Time ns_to_stamp(uint64_t ns) {
    builtin_interfaces::msg::Time t;
    t.sec    = static_cast<int32_t>(ns / 1'000'000'000ULL);
    t.nanosec = static_cast<uint32_t>(ns % 1'000'000'000ULL);
    return t;
  }

  void camera_loop() {
    while (!stop_.load()) {
      auto item = camera_q_.pop(stop_);
      if (!item || item->timestamp_ns == 0) continue;

      auto msg = std::make_unique<sensor_msgs::msg::CompressedImage>();
      msg->header.stamp    = ns_to_stamp(item->timestamp_ns);
      msg->header.frame_id = frame_id_or_default("camera_link", "camera_link", "camera");
      msg->format          = "jpeg";
      msg->data            = std::move(item->jpeg_data);
      color_pub_->publish(std::move(msg));
    }
  }

  void depth_loop() {
    while (!stop_.load()) {
      auto item = depth_q_.pop(stop_);
      if (!item || item->timestamp_ns == 0 || item->width == 0 || item->height == 0) continue;

      auto msg = std::make_unique<sensor_msgs::msg::Image>();
      msg->header.stamp    = ns_to_stamp(item->timestamp_ns);
      msg->header.frame_id = frame_id_or_default(item->frame_id, "camera_depth", "depth");
      msg->width           = item->width;
      msg->height          = item->height;
      msg->encoding        = "16UC1";
      msg->is_bigendian    = false;
      msg->step            = item->width * sizeof(uint16_t);
      msg->data.resize(item->depth_data.size() * sizeof(uint16_t));
      std::memcpy(msg->data.data(), item->depth_data.data(), msg->data.size());
      depth_pub_->publish(std::move(msg));
    }
  }

  void imu_loop() {
    while (!stop_.load()) {
      auto item = imu_q_.pop(stop_);
      if (!item || item->timestamp() == 0) continue;

      auto msg = std::make_unique<sensor_msgs::msg::Imu>();
      msg->header.stamp    = ns_to_stamp(item->timestamp());
      msg->header.frame_id = frame_id_or_default(item->frame_id(), "imu_link", "imu");
      msg->orientation.x   = item->orientation().x();
      msg->orientation.y   = item->orientation().y();
      msg->orientation.z   = item->orientation().z();
      msg->orientation.w   = item->orientation().w();
      msg->angular_velocity.x    = item->gyro().x();
      msg->angular_velocity.y    = item->gyro().y();
      msg->angular_velocity.z    = item->gyro().z();
      msg->linear_acceleration.x = item->accel().x();
      msg->linear_acceleration.y = item->accel().y();
      msg->linear_acceleration.z = item->accel().z();

      geometry_msgs::msg::PoseStamped pose;
      pose.header = msg->header;
      pose.header.frame_id = msg->header.frame_id;
      pose.pose.orientation = msg->orientation;
      pose.pose.position.x = 0.0;
      pose.pose.position.y = 0.0;
      pose.pose.position.z = 0.04;

      imu_pub_->publish(std::move(msg));
      imu_pose_pub_->publish(std::move(pose));
    }
  }

  void gps_loop() {
    while (!stop_.load()) {
      auto item = gps_q_.pop(stop_);
      if (!item || item->timestamp() == 0) continue;

      auto msg = std::make_unique<sensor_msgs::msg::NavSatFix>();
      msg->header.stamp    = ns_to_stamp(item->timestamp());
      msg->header.frame_id = frame_id_or_default(item->frame_id(), "gps_link", "gps");
      msg->status.status   = static_cast<int8_t>(item->status().status());
      msg->status.service  = static_cast<uint16_t>(item->status().service());
      msg->latitude        = item->latitude();
      msg->longitude       = item->longitude();
      msg->altitude        = item->altitude();
      const auto& cov = item->position_covariance();
      for (int i = 0, n = std::min(9, cov.size()); i < n; ++i) {
        msg->position_covariance[i] = cov[i];
      }
      msg->position_covariance_type =
        static_cast<uint8_t>(item->position_covariance_type());
      gps_pub_->publish(std::move(msg));

      if (!gps_origin_.has_value()) {
        gps_origin_ = std::make_pair(item->latitude(), item->longitude());
      }

      const double origin_lat = gps_origin_->first;
      const double origin_lon = gps_origin_->second;
      constexpr double kDegToRad = 0.017453292519943295;
      const double lat_scale = 111320.0;
      const double lon_scale = std::cos(origin_lat * kDegToRad) * 111320.0;

      geometry_msgs::msg::PointStamped gps_point;
      gps_point.header.stamp = ns_to_stamp(item->timestamp());
      gps_point.header.frame_id = "base_link";
      gps_point.point.x = (item->longitude() - origin_lon) * lon_scale;
      gps_point.point.y = (item->latitude() - origin_lat) * lat_scale;
      gps_point.point.z = item->altitude();
      gps_point_pub_->publish(std::move(gps_point));
    }
  }

  void pointcloud_loop() {
    while (!stop_.load()) {
      auto item = pcl_q_.pop(stop_);
      if (!item || item->timestamp() == 0) continue;

      auto msg = std::make_unique<sensor_msgs::msg::PointCloud2>();
      msg->header.stamp    = ns_to_stamp(item->timestamp());
      msg->header.frame_id = frame_id_or_default(item->frame_id(), "camera_depth", "pointcloud");
      msg->height          = item->height();
      msg->width           = item->width();
      msg->is_bigendian    = item->is_bigendian();
      msg->point_step      = item->point_step();
      msg->row_step        = item->row_step();
      msg->is_dense        = item->is_dense();

      const std::string& raw = item->data();
      msg->data.assign(reinterpret_cast<const uint8_t*>(raw.data()),
                       reinterpret_cast<const uint8_t*>(raw.data()) + raw.size());

      for (const auto& f : item->fields()) {
        sensor_msgs::msg::PointField pf;
        pf.name     = f.name();
        pf.offset   = f.offset();
        pf.datatype = static_cast<uint8_t>(f.datatype());
        pf.count    = f.count();
        msg->fields.push_back(std::move(pf));
      }

      pcl_pub_->publish(std::move(msg));
    }
  }
};

}  // namespace sensorstream


int main(int argc, char* argv[]) {
  rclcpp::init(argc, argv);

  try {
    auto node = std::make_shared<sensorstream::SensorStreamNode>();

    const int wifi_port = node->wifi_port();
    const int usb_port  = node->usb_port();

    sensorstream::print_banner(wifi_port, usb_port);

    // Capture node by value so the shared_ptr refcount keeps the node alive
    // even if stop_flag races with thread teardown.
    sensorstream::MessageCallbacks cb;
    cb.on_camera     = [node](sensorstream::CameraFrame f) { node->enqueue_camera(std::move(f));     };
    cb.on_depth      = [node](sensorstream::DepthFrame f)  { node->enqueue_depth(std::move(f));      };
    cb.on_imu        = [node](sensor::IMUData d)           { node->enqueue_imu(std::move(d));        };
    cb.on_gps        = [node](sensor::NavSatFix d)         { node->enqueue_gps(std::move(d));        };
    cb.on_pointcloud = [node](sensor::PointCloud2 d)       { node->enqueue_pointcloud(std::move(d)); };
    cb.on_mode       = [node](const std::string& mode)     { node->publish_mode(mode);               };

    std::atomic<bool> stop_flag{false};
    rclcpp::on_shutdown([&stop_flag]() { stop_flag.store(true); });

    auto launch_worker = [&stop_flag](const char* name, auto&& fn) {
      return std::thread([&stop_flag, name, fn = std::forward<decltype(fn)>(fn)]() mutable {
        try {
          fn();
        } catch (const std::exception& ex) {
          RCLCPP_ERROR(rclcpp::get_logger("sensorstream"), "%s worker failed: %s", name, ex.what());
          stop_flag.store(true);
          rclcpp::shutdown();
        } catch (...) {
          RCLCPP_ERROR(rclcpp::get_logger("sensorstream"), "%s worker failed with unknown error", name);
          stop_flag.store(true);
          rclcpp::shutdown();
        }
      });
    };

    std::thread wifi_thread = launch_worker("wifi", [&] {
      sensorstream::start_wifi_server(cb, wifi_port, stop_flag);
    });
    std::thread usb_thread = launch_worker("usb", [&] {
      sensorstream::start_usb_client(cb, usb_port, stop_flag);
    });

    rclcpp::spin(node);

    stop_flag.store(true);
    if (wifi_thread.joinable()) wifi_thread.join();
    if (usb_thread.joinable())  usb_thread.join();
  } catch (const std::exception& ex) {
    RCLCPP_FATAL(rclcpp::get_logger("sensorstream"), "sensorstream_node failed to start: %s", ex.what());
    rclcpp::shutdown();
    return 1;
  } catch (...) {
    RCLCPP_FATAL(rclcpp::get_logger("sensorstream"), "sensorstream_node failed to start with unknown error");
    rclcpp::shutdown();
    return 1;
  }

  rclcpp::shutdown();
  return 0;
}
