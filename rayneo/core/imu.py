"""RayNeo Desktop v5 · geometria del tracciamento."""
import math

VID = 0x1bbb
PID = 0xaf50

POLL_HZ = 120

# RayNeo Neo 4 Pro: same optical pitch correction used by XRLinuxDriver.
# The upstream driver identifies the RayNeo device with -14 degrees and
# applies this correction before exposing the pose.
RAYNEO_PITCH_ADJUSTMENT_DEG = -14.0


def _eus_to_nwu(x, y, z, w):
    """EUS → NWU come fa xrDriver: {w=q.w, x=-q.z, y=-q.x, z=q.y}"""
    return (-z, -x, y, w)


class ImuDriver:
    @staticmethod
    def _quat_conjugate(q):
        x, y, z, w = q
        return (-x, -y, -z, w)

    @staticmethod
    def _quat_multiply(a, b):
        ax, ay, az, aw = a
        bx, by, bz, bw = b
        return (
            aw*bx + ax*bw + ay*bz - az*by,
            aw*by - ax*bz + ay*bw + az*bx,
            aw*bz + ax*by - ay*bx + az*bw,
            aw*bw - ax*bx - ay*by - az*bz,
        )

    @staticmethod
    def _quat_normalize(q):
        n = math.sqrt(sum(v*v for v in q))
        if n < 1e-8:
            return (0.0, 0.0, 0.0, 1.0)
        return tuple(v/n for v in q)

    @classmethod
    def _euler_pitch_quat(cls, degrees):
        """Quaternion for the RayNeo optical pitch correction (Y axis)."""
        half = math.radians(degrees) * 0.5
        return (0.0, math.sin(half), 0.0, math.cos(half))
