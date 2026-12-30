from launch import LaunchDescription
from launch_ros.actions import Node
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))

from launch_common import load_text_file

def generate_launch_description():
    this_dir = os.path.dirname(__file__)
    urdf_path = os.path.join(this_dir, '..', 'urdf', 'iphone.urdf')
    robot_desc = load_text_file(urdf_path)

    robot_description_publisher = Node(
        package='sensorstream_driver',
        executable='robot_description_publisher',
        name='robot_description_publisher',
        output='screen',
        parameters=[{
            'urdf_path': urdf_path,
            'topic_name': '/robot_description',
        }]
    )

    simulator = Node(
        package='sensorstream_driver',
        executable='iphone_simulator',
        name='iphone_simulator',
        output='screen'
    )

    rsp = Node(
        package='robot_state_publisher',
        executable='robot_state_publisher',
        name='robot_state_publisher',
        output='screen',
        parameters=[{'robot_description': robot_desc}]
    )

    return LaunchDescription([
        simulator,
        robot_description_publisher,
        rsp,
    ])
