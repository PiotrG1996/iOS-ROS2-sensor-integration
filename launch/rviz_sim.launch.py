import os
import sys

sys.path.insert(0, os.path.dirname(__file__))

from launch import LaunchDescription
from launch.actions import IncludeLaunchDescription
from launch.launch_description_sources import PythonLaunchDescriptionSource


def generate_launch_description():
    this_dir = os.path.dirname(__file__)
    demo_launch = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(os.path.join(this_dir, 'demo.launch.py')),
        launch_arguments={'mode': 'sim'}.items(),
    )

    return LaunchDescription([demo_launch])
