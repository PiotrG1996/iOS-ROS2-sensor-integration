#!/usr/bin/env bash
set -euo pipefail

workspace_dir="/home/nvidia/Desktop/PhD/ROS"
log_file="$(mktemp)"

cleanup() {
  rm -f "${log_file}"
}
trap cleanup EXIT

set +u
source /opt/ros/humble/setup.bash
source "${workspace_dir}/install/setup.bash"
set -u

timeout 20s xvfb-run -a ros2 launch sensorstream_driver auto_launch.launch.py >"${log_file}" 2>&1 || status=$?
status=${status:-0}

if [[ "${status}" -ne 124 && "${status}" -ne 0 ]]; then
  cat "${log_file}"
  exit "${status}"
fi

if grep -Ei 'malformed|failed to load file|Unable to load|No plugin found' "${log_file}"; then
  cat "${log_file}"
  exit 1
fi

grep -Eq 'sensorstream_node|WiFi server listening|qr_server.py|rviz2|OpenGl version' "${log_file}" || {
  cat "${log_file}"
  exit 1
}