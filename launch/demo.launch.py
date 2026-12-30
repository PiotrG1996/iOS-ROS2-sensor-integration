from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, ExecuteProcess, GroupAction
from launch.conditions import IfCondition
from launch.substitutions import LaunchConfiguration, PythonExpression
from launch_ros.actions import Node
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))

from launch_common import load_text_file, make_rviz_command


def generate_launch_description():
    mode = LaunchConfiguration('mode')
    wifi_port = LaunchConfiguration('wifi_port')
    usb_port = LaunchConfiguration('usb_port')
    qr_port = LaunchConfiguration('qr_port')
    mode_file = LaunchConfiguration('mode_file')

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
        output='screen',
        condition=IfCondition(PythonExpression(["'", mode, "' == 'sim' "]))
    )

    sensor_driver = Node(
        package='sensorstream_driver',
        executable='sensorstream_node',
        name='sensorstream_driver',
        parameters=[{
            'wifi_port': wifi_port,
            'usb_port': usb_port,
            'mode_file': mode_file,
        }],
        output='screen',
        condition=IfCondition(PythonExpression(["'", mode, "' == 'live' "]))
    )

    rsp = Node(
        package='robot_state_publisher',
        executable='robot_state_publisher',
        name='robot_state_publisher',
        output='screen',
        parameters=[{'robot_description': robot_desc}]
    )

    rviz = make_rviz_command(this_dir)

    qr_server = ExecuteProcess(
        cmd=[os.path.join(this_dir, '..', 'scripts', 'qr_server.py'), '--wifi-port', wifi_port, '--mode-file', mode_file, '--http-port', qr_port],
        output='screen',
        condition=IfCondition(PythonExpression(["'", mode, "' == 'live' "]))
    )

    return LaunchDescription([
        DeclareLaunchArgument('mode', default_value='sim'),
        DeclareLaunchArgument('wifi_port', default_value='5678'),
        DeclareLaunchArgument('usb_port', default_value='2345'),
        DeclareLaunchArgument('qr_port', default_value='8000'),
        DeclareLaunchArgument('mode_file', default_value='/tmp/sensorstream_driver_mode.txt'),
        simulator,
        sensor_driver,
        robot_description_publisher,
        rsp,
        qr_server,
        rviz,
    ])