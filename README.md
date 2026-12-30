# sensorstream_driver

A ROS 2 package for streaming iPhone SensorStream data into ROS 2 and RViz.

## Summary

- **Modes:** `sim` for fake sensor data, `live` for iPhone data.
- **Transport:** WiFi and USB support for live connection.
- **Outputs:** camera, depth, IMU, GPS, point cloud, and RViz-friendly pose topics.
- **RViz:** ships with an iPhone URDF, simulator, QR helper, and `/robot_description` publisher.

## Two Modes

Use the same RViz layout in both modes:

1. `sim`: publish dummy RGB, depth, IMU, GPS, and point cloud data.
2. `live`: show the QR workflow and publish real iPhone sensor data.

Basic flow:

1. Build the package.
2. Start `demo.launch.py mode:=sim` to verify the dummy data pipeline.
3. Start `demo.launch.py mode:=live` to show the QR code and wait for the iPhone connection.
4. Scan the QR code from the iPhone SensorStream app.
5. Confirm that the same RViz displays now show live iPhone data.
6. If the phone disconnects, fall back to the simulator.

## RViz Simulation

The simulator publishes fake RGB, depth, IMU, GPS, and point cloud data for RViz verification without a physical iPhone.

The RViz config uses `base_link` as the fixed frame and matches the bundled URDF.

The simulator publishes these topics:

- `/color_image/compressed` - compressed RGB camera frames for RViz
- `/depth_image` - 16-bit depth image in `16UC1`
- `/imu/data` - simulated IMU data
- `/gps/fix` - simulated GPS fix
- `/pointcloud` - point cloud generated from the depth stream

To launch the simulator and RViz together:

```bash
source /opt/ros/humble/setup.bash
colcon build --packages-select sensorstream_driver
source install/setup.bash
ros2 launch sensorstream_driver demo.launch.py mode:=sim
```

If you only want the simulated sensor data, run:

```bash
ros2 run sensorstream_driver iphone_simulator
```

If you want the QR helper server together with RViz, use:

```bash
ros2 launch sensorstream_driver demo.launch.py mode:=live
```

If you only need the simulator and TF tree without RViz, use:

```bash
ros2 launch sensorstream_driver simulator.launch.py
```

If RViz is running on a headless machine, you will need a display server such as X11 forwarding, VNC, or Xvfb.

## Quickstart (reproducible)

Prerequisites:

- Ubuntu with ROS 2 Humble installed and sourced (`source /opt/ros/humble/setup.bash`).
- Build tools: `colcon`, CMake, a C++ toolchain.
- Optional: `libprotobuf-dev` and `protobuf-compiler` to enable the full driver; `libusbmuxd-dev` to enable USB transport.

Recommended install (Debian/Ubuntu):

```bash
sudo apt update
sudo apt install -y python3-colcon-common-extensions build-essential cmake \
  libprotobuf-dev protobuf-compiler libusbmuxd-dev xvfb
```

Clone into the ROS workspace at `/home/nvidia/Desktop/PhD/ROS` and build:

```bash
# from /home/nvidia/Desktop/PhD/ROS
git clone <repo> src/iOS-ROS2-sensor-integration
colcon build --packages-select sensorstream_driver
source install/setup.bash
```

Run the RViz simulator (interactive):

```bash
source /opt/ros/humble/setup.bash
source install/setup.bash
ros2 launch sensorstream_driver demo.launch.py mode:=sim
```

Run the live QR + RViz workflow (starts the driver, QR server, and RViz):

```bash
source /opt/ros/humble/setup.bash
source install/setup.bash
ros2 launch sensorstream_driver demo.launch.py mode:=live
```

Headless (CI or server) — run smoke tests under Xvfb:

```bash
# run both smoke tests (installed by CMake as package tests)
colcon build --packages-select sensorstream_driver
colcon test --packages-select sensorstream_driver
colcon test-result --verbose
```

Or run an individual test script directly (useful for debugging):

```bash
./src/iOS-ROS2-sensor-integration/test/rviz_sim_launch_smoke.sh
./src/iOS-ROS2-sensor-integration/test/auto_launch_smoke.sh
```

## Troubleshooting

- RViz STL mesh errors: RViz requires binary STL files. If you see "malformed" or "starts with 'solid'" errors, convert the mesh to binary STL (we include a binary `iphone_body.stl` in `meshes/`).
- Headless DISPLAY problems: If RViz fails to open on remote hosts, run under `xvfb-run -a` or use X11/VNC and ensure `DISPLAY` and `XAUTHORITY` are set correctly.
- USB transport disabled: If the runtime warns that USB transport is disabled, install `libusbmuxd-dev` and rebuild to enable it.
- RViz plugins: Some environments lack certain RViz plugins; this package uses standard RViz displays (`RobotModel`, `Image`, `PointCloud2`, `Pose`) to maximize compatibility.

If something still fails, run the smoke tests above to capture logs that show rviz, robot_state_publisher, and sensorstream_node startup traces.

## Live iPhone + QR Connect

To connect a physical iPhone and visualize live data in RViz:

```bash
source /opt/ros/humble/setup.bash
colcon build --packages-select sensorstream_driver
source install/setup.bash
ros2 launch sensorstream_driver auto_launch.launch.py
```

This launch starts:

- `sensorstream_node` (live iPhone sensor receiver)
- `robot_description_publisher` (publishes the URDF to `/robot_description` for RViz)
- `robot_state_publisher` (iPhone URDF model in TF)
- `rviz2` (preloaded displays)
- `qr_server.py` (serves a QR page at `http://<host-ip>:8000/`)

The live node publishes `/mode` as a latched `std_msgs/msg/String` topic and switches from `waiting_for_iphone` to `wifi_live` or `usb_live` when a device connects.

Open the QR page from the iPhone and scan the endpoint (`<host-ip>:5678`) in the SensorStream app.

You can override ports:

```bash
ros2 launch sensorstream_driver auto_launch.launch.py wifi_port:=9000 usb_port:=3000 qr_port:=9001
```

## Published Topics

| Topic                    | Type                                | QoS                      | Description              |
|--------------------------|-------------------------------------|--------------------------|--------------------------|
| `color_image/compressed` | `sensor_msgs/msg/CompressedImage`   | Best effort, last 5 | JPEG camera frames       |
| `depth_image`            | `sensor_msgs/msg/Image`             | Reliable, last 10   | 16-bit depth (16UC1)     |
| `imu/data`               | `sensor_msgs/msg/Imu`               | Reliable, last 10   | Accelerometer & gyroscope|
| `gps/fix`                | `sensor_msgs/msg/NavSatFix`         | Reliable, last 10   | GPS position             |
| `pointcloud`             | `sensor_msgs/msg/PointCloud2`       | Best effort, last 5 | 3D point cloud           |
| `imu/orientation`        | `geometry_msgs/msg/PoseStamped`     | Reliable, last 10   | RViz IMU orientation pose|
| `gps/point`              | `geometry_msgs/msg/PointStamped`    | Reliable, last 10   | RViz-friendly GPS point  |
| `mode`                   | `std_msgs/msg/String`               | Latched, reliable    | Live connection state    |

## Parameters

| Parameter   | Default | Description                          |
|-------------|---------|--------------------------------------|
| `wifi_port` | `5678`  | TCP port for WiFi connections        |
| `usb_port`  | `2345`  | Port for USB (PeerTalk) connections  |

## Requirements

- ROS 2 (Humble or later)
- `libprotobuf-dev` and `protobuf-compiler`
- `libusbmuxd-dev` (libusbmuxd 2.0)

Install dependencies on Ubuntu/Debian:

```bash
sudo apt install libprotobuf-dev protobuf-compiler libusbmuxd-dev
```

## Building

```bash
# From your colcon workspace
colcon build --packages-select sensorstream_driver
source install/setup.bash
```

## Usage

### Basic

```bash
ros2 run sensorstream_driver sensorstream_node
```

### With custom ports

```bash
ros2 run sensorstream_driver sensorstream_node --ros-args \
  -p wifi_port:=9000 \
  -p usb_port:=3000
```

### Using multiple devices

You can override the node name and namespace to run multiple instances for use with multiple iPhones.

Example:

```bash
# Device 1
ros2 run sensorstream_driver sensorstream_node --ros-args \
  -r __ns:=/iphone_1 \
  -r __node:=sensorstream_node_1 \
  -p wifi_port:=5678 \
  -p usb_port:=2345

# Device 2 (in a different terminal)
ros2 run sensorstream_driver sensorstream_node --ros-args \
  -r __ns:=/iphone_2 \
  -r __node:=sensorstream_node_2 \
  -p wifi_port:=5679 \
  -p usb_port:=2346
```

## RViz Check

To verify the RViz demo end to end:

1. Build the package with `colcon build --packages-select sensorstream_driver`.
2. Source the workspace with `source install/setup.bash`.
3. Launch `ros2 launch sensorstream_driver demo.launch.py mode:=sim` for simulator mode.
4. Confirm that RViz opens with the `Grid`, `RobotModel`, `Phone Origin`, `Color Image`, `Depth Image`, `PointCloud`, and `IMU Orientation` displays enabled.
5. Launch `ros2 launch sensorstream_driver demo.launch.py mode:=live` for live mode.
6. Scan the QR code from the iPhone SensorStream app and confirm the same RViz displays update with live data.

For live iPhone data, confirm that the `Color Image` display uses `/color_image/compressed`, the `Depth Image` and `PointCloud` displays update, and the `IMU Orientation` arrow follows the phone pose.





