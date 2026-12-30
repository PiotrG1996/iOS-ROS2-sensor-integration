import os

from launch.actions import ExecuteProcess


def load_text_file(file_path):
    try:
        with open(file_path, 'r') as handle:
            return handle.read()
    except Exception:
        return ''


def make_rviz_command(launch_dir):
    rviz_config = os.path.join(launch_dir, '..', 'rviz', 'iphone_sim.rviz')
    # Use the current DISPLAY if available; only set XAUTHORITY when present.
    display = os.environ.get('DISPLAY', ':0')
    xauthority = os.environ.get('XAUTHORITY')
    cmd = ['env', f'DISPLAY={display}']
    if xauthority:
        cmd.append(f'XAUTHORITY={xauthority}')
    cmd += ['rviz2', '-d', rviz_config]
    return ExecuteProcess(
        cmd=cmd,
        output='screen'
    )