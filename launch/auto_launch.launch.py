import os
import sys

sys.path.insert(0, os.path.dirname(__file__))

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, IncludeLaunchDescription
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration


def generate_launch_description():
    this_dir = os.path.dirname(__file__)
    demo_launch = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(os.path.join(this_dir, 'demo.launch.py')),
        launch_arguments={
            'mode': 'live',
            'wifi_port': LaunchConfiguration('wifi_port'),
            'usb_port': LaunchConfiguration('usb_port'),
            'mode_file': LaunchConfiguration('mode_file'),
        }.items(),
    )

    return LaunchDescription([
        DeclareLaunchArgument('wifi_port', default_value='5678'),
        DeclareLaunchArgument('usb_port', default_value='2345'),
        DeclareLaunchArgument('qr_port', default_value='8000'),
        DeclareLaunchArgument('mode_file', default_value='/tmp/sensorstream_driver_mode.txt'),
        demo_launch,
    ])
