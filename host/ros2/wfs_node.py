#!/usr/bin/env python3
"""The ROS 2 node of the WorldFS bridge (P1-26): rclpy glue over translate.py.

    ros2 run <package> wfs_node --ros-args -p world_root:=/world -p read_only:=false

PLACEHOLDER: this wrapper was NOT run and has no test. rclpy and a ROS 2 installation are not on the
build machine (no /opt/ros, `import rclpy` fails), so every rclpy call below is written from the
documented rclpy API and is unchecked. VERIFY with ROS 2: Node, declare_parameter, create_publisher,
create_subscription, create_timer, rclpy.spin and the std_msgs/String message on the target distro.
It is kept as small as it can be on purpose: every decision is in translate.py, which is tested.

Subscribes /wfs/move; publishes /wfs/move_result and, every `inventory_period_s`, /wfs/inventory.
The topic and the message formats are in translate.py.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "mount"))
import translate                                          # noqa: E402
from world_backend import DirWorld                        # noqa: E402


def main(args=None):
    # imported here so that this file loads (and translate.py is usable) where ROS 2 is not installed
    import rclpy
    from rclpy.node import Node
    from std_msgs.msg import String

    class WfsBridge(Node):
        def __init__(self):
            super().__init__("wfs_bridge")
            self.declare_parameter("world_root", "/world")
            self.declare_parameter("read_only", False)
            self.declare_parameter("inventory_period_s", translate.INVENTORY_PERIOD_S)
            self.world = DirWorld(self.get_parameter("world_root").value)
            self.read_only = bool(self.get_parameter("read_only").value)
            self.result_pub = self.create_publisher(String, translate.TOPIC_MOVE_RESULT, 10)
            self.inventory_pub = self.create_publisher(String, translate.TOPIC_INVENTORY, 1)
            self.create_subscription(String, translate.TOPIC_MOVE, self.on_move, 10)
            self.create_timer(float(self.get_parameter("inventory_period_s").value), self.on_timer)

        def on_move(self, msg):
            # ponytail: a move blocks this callback until the tree answers, and the inventory timer
            # waits with it; a MultiThreadedExecutor and a callback group if that must not stall.
            out = String()
            out.data = translate.move_result(self.world, msg.data, self.read_only)
            self.result_pub.publish(out)

        def on_timer(self):
            out = String()
            out.data = translate.inventory(self.world)
            self.inventory_pub.publish(out)

    rclpy.init(args=args)
    node = WfsBridge()
    try:
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == "__main__":
    main()
