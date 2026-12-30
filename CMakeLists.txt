cmake_minimum_required(VERSION 3.16)
project(sensorstream_driver)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# -------------------------
# ROS 2 dependencies
# -------------------------
find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(std_msgs REQUIRED)

# -------------------------
# Protobuf
# -------------------------
find_package(Protobuf QUIET)

if(Protobuf_FOUND)
  message(STATUS "Found Protobuf; building the full SensorStream driver")

  # -------------------------
  # libusbmuxd (direct USB connection to iOS devices, replaces iproxy)
  # -------------------------
  find_path(USBMUXD_INCLUDE_DIR NAMES usbmuxd.h)
  find_library(USBMUXD_LIBRARY NAMES usbmuxd)

  if(USBMUXD_INCLUDE_DIR AND USBMUXD_LIBRARY)
    set(USBMUXD_FOUND TRUE)
    set(USBMUXD_INCLUDE_DIRS ${USBMUXD_INCLUDE_DIR})
    set(USBMUXD_LIBRARIES ${USBMUXD_LIBRARY})
  else()
    set(USBMUXD_FOUND FALSE)
  endif()

  if(USBMUXD_FOUND)
    message(STATUS "Found libusbmuxd; USB transport enabled")
  else()
    message(STATUS "libusbmuxd not found; USB transport disabled")
  endif()

  set(PROTO_DIR ${CMAKE_CURRENT_SOURCE_DIR}/proto)
  set(PROTO_FILE ${PROTO_DIR}/sensor.proto)
  protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS ${PROTO_FILE})

  add_library(protocol_handler
    src/protocol_handler.cpp
    ${PROTO_SRCS}
  )

  target_include_directories(protocol_handler PUBLIC
    include
    ${CMAKE_CURRENT_BINARY_DIR}
    ${Protobuf_INCLUDE_DIRS}
  )

  if(USBMUXD_FOUND)
    target_include_directories(protocol_handler PUBLIC ${USBMUXD_INCLUDE_DIRS})
    target_compile_definitions(protocol_handler PUBLIC SENSORSTREAM_HAS_USBMUXD=1)
  endif()

  target_link_libraries(protocol_handler ${Protobuf_LIBRARIES})

  if(USBMUXD_FOUND)
    target_link_libraries(protocol_handler ${USBMUXD_LIBRARIES})
  endif()

  ament_target_dependencies(protocol_handler rclcpp)

  add_executable(sensorstream_node
    src/sensorstream_node.cpp
    src/banner.cpp
    src/qrcodegen.cpp
  )

  target_include_directories(sensorstream_node PRIVATE
    include
    ${CMAKE_CURRENT_BINARY_DIR}
    ${Protobuf_INCLUDE_DIRS}
  )

  target_link_libraries(sensorstream_node
    protocol_handler
    ${Protobuf_LIBRARIES}
  )

  ament_target_dependencies(sensorstream_node rclcpp sensor_msgs geometry_msgs std_msgs)
endif()

add_executable(robot_description_publisher
  src/robot_description_publisher.cpp
)

target_include_directories(robot_description_publisher PRIVATE
  include
)

ament_target_dependencies(robot_description_publisher rclcpp std_msgs)

# -------------------------
# Executable: iphone_simulator (publishes fake sensor data for RViz)
# -------------------------
add_executable(iphone_simulator
  src/iphone_simulator.cpp
)

target_include_directories(iphone_simulator PRIVATE
  include
  ${CMAKE_CURRENT_BINARY_DIR}
)

ament_target_dependencies(iphone_simulator rclcpp sensor_msgs geometry_msgs std_msgs)

# -------------------------
# Install
# -------------------------
if(TARGET sensorstream_node)
  install(TARGETS sensorstream_node
    DESTINATION lib/${PROJECT_NAME}
  )
endif()

if(TARGET robot_description_publisher)
  install(TARGETS robot_description_publisher
    DESTINATION lib/${PROJECT_NAME}
  )
endif()

install(TARGETS iphone_simulator
  DESTINATION lib/${PROJECT_NAME}
)

# Install launch and visualization assets
install(DIRECTORY launch rviz urdf meshes
  DESTINATION share/${PROJECT_NAME}
)

# Install scripts (QR server)
install(DIRECTORY scripts/
  DESTINATION share/${PROJECT_NAME}/scripts
  FILE_PERMISSIONS OWNER_EXECUTE OWNER_WRITE OWNER_READ GROUP_READ WORLD_READ
)

ament_package()
