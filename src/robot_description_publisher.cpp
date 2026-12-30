#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include <rclcpp/rclcpp.hpp>
#include <std_msgs/msg/string.hpp>

namespace sensorstream {

class RobotDescriptionPublisher : public rclcpp::Node {
public:
  RobotDescriptionPublisher() : Node("robot_description_publisher") {
    declare_parameter("urdf_path", std::string());
    declare_parameter("topic_name", std::string("/robot_description"));
    declare_parameter("publish_period_ms", 2000);

    urdf_path_ = get_parameter("urdf_path").as_string();
    topic_name_ = get_parameter("topic_name").as_string();
    publish_period_ms_ = get_parameter("publish_period_ms").as_int();

    if (urdf_path_.empty()) {
      throw std::runtime_error("robot_description_publisher: urdf_path parameter is required");
    }

    description_ = load_file(urdf_path_);
    publisher_ = create_publisher<std_msgs::msg::String>(
      topic_name_, rclcpp::QoS(1).reliable().transient_local());

    publish();
    timer_ = create_wall_timer(
      std::chrono::milliseconds(publish_period_ms_),
      [this]() { publish(); });
  }

private:
  static std::string load_file(const std::string& path) {
    std::ifstream input(path);
    if (!input.is_open()) {
      throw std::runtime_error("robot_description_publisher: failed to open URDF file: " + path);
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
  }

  void publish() {
    auto message = std::make_unique<std_msgs::msg::String>();
    message->data = description_;
    publisher_->publish(std::move(message));
  }

  std::string urdf_path_;
  std::string topic_name_;
  int publish_period_ms_{2000};
  std::string description_;
  rclcpp::Publisher<std_msgs::msg::String>::SharedPtr publisher_;
  rclcpp::TimerBase::SharedPtr timer_;
};

}  // namespace sensorstream

int main(int argc, char* argv[]) {
  rclcpp::init(argc, argv);
  try {
    rclcpp::spin(std::make_shared<sensorstream::RobotDescriptionPublisher>());
  } catch (const std::exception& ex) {
    RCLCPP_FATAL(rclcpp::get_logger("sensorstream"), "robot_description_publisher failed: %s", ex.what());
    rclcpp::shutdown();
    return 1;
  }

  rclcpp::shutdown();
  return 0;
}