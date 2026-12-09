"""The simulated depth camera: offscreen colour and depth render of a plant snapshot.

Conventions (shared with the perception lane, so do not change them quietly):
  * Image: WFS_CAM_W x WFS_CAM_H. Row 0 is the top. With the overhead camera of scene.py, image
    up is world +x (toward the shelf) and image right is world -y.
  * Depth: uint16 millimetres of z-depth (distance along the optical axis, not along the ray).
    0 means no measurement: nothing hit, or outside WFS_DEPTH_MIN_M..WFS_DEPTH_MAX_M.
  * Intrinsics: square pixels, fy = (H/2) / tan(fovy/2), fx = fy, principal point at the pixel
    centre of the image, cx = (W-1)/2 and cy = (H-1)/2 (pixel centres at integer coordinates, the
    OpenCV convention).
  * cam_pose: camera-to-world, which is camera-to-bench because the world frame is the bench
    frame (see scene.py). Rotation follows the OpenCV camera axes: x right, y down, z forward.
    MuJoCo's own camera frame is x right, y up, looking down -z, so R_opencv = R_mujoco *
    diag(1, -1, -1). The quaternion is (w, x, y, z).
"""
import copy
import io
import math

import mujoco
import numpy as np
from PIL import Image

import bridges
import cfg

JPEG_QUALITY = 85


class Camera:
    """Owns one mujoco.Renderer, which must be used from the thread that created it."""

    def __init__(self, model, name="overhead", width=None, height=None):
        self.model = model
        self.width = width or cfg.get("WFS_CAM_W")
        self.height = height or cfg.get("WFS_CAM_H")
        self.id = mujoco.mj_name2id(model, mujoco.mjtObj.mjOBJ_CAMERA, name)
        if self.id < 0:
            raise ValueError(f"scene has no camera named {name!r}")
        self.name = name
        fy = (self.height / 2) / math.tan(math.radians(model.cam_fovy[self.id]) / 2)
        self.intrinsics = (fy, fy, (self.width - 1) / 2, (self.height - 1) / 2)
        self._depth_min_mm = cfg.get("WFS_DEPTH_MIN_M") * 1000
        self._depth_max_mm = cfg.get("WFS_DEPTH_MAX_M") * 1000
        # A sensor needs no anti-aliasing (it blurs object edges and segmentation ids) and it costs
        # time on a laptop GPU. The setting is read when the renderer makes its GL context, so the
        # model is put back at once and a viewer or a still made from it keeps its own quality.
        quality, samples = model.vis.quality, model.vis.quality.offsamples
        quality.offsamples = 0
        try:
            self._r = mujoco.Renderer(model, self.height, self.width)
        finally:
            quality.offsamples = samples

    def _snapshot(self, data):
        # Render from a copy: mj_forward on the live data would change its warm start and make a
        # run with cameras differ from a run without.
        snap = copy.copy(data)
        mujoco.mj_forward(self.model, snap)
        return snap

    def pose(self, data):
        """Camera-to-world pose in the OpenCV convention: ((x, y, z), (w, x, y, z))."""
        r_mj = np.array(data.cam_xmat[self.id]).reshape(3, 3)
        r_cv = r_mj @ np.diag([1.0, -1.0, -1.0])
        q = np.zeros(4)
        mujoco.mju_mat2Quat(q, r_cv.reshape(9))
        return tuple(float(x) for x in data.cam_xpos[self.id]), tuple(float(x) for x in q)

    def render(self, data):
        """Return (rgb uint8 HxWx3, depth uint16 HxW millimetres, pose) for a state."""
        snap = self._snapshot(data)
        self._r.update_scene(snap, camera=self.name)
        rgb = self._r.render().copy()
        flags = self._r.scene.flags    # depth does not depend on light: skip the shadow pass
        shadow, flags[mujoco.mjtRndFlag.mjRND_SHADOW] = flags[mujoco.mjtRndFlag.mjRND_SHADOW], 0
        self._r.enable_depth_rendering()
        depth_m = self._r.render().copy()
        self._r.disable_depth_rendering()
        flags[mujoco.mjtRndFlag.mjRND_SHADOW] = shadow
        mm = np.rint(depth_m.astype(np.float64) * 1000.0)
        mm[~np.isfinite(mm) | (mm < self._depth_min_mm) | (mm > self._depth_max_mm)] = 0
        return rgb, mm.astype(np.uint16), self.pose(snap)

    def geom_ids(self, data):
        """HxW array of the geom id under each pixel, -1 for background. For tests."""
        snap = self._snapshot(data)
        self._r.update_scene(snap, camera=self.name)
        self._r.enable_segmentation_rendering()
        seg = self._r.render()[..., 0].copy()
        self._r.disable_segmentation_rendering()
        return seg

    def capture(self, data, seq, t_ns):
        """One TCP frame record (header, JPEG colour, raw uint16 depth) for a state."""
        rgb, depth_mm, pose = self.render(data)
        buf = io.BytesIO()
        Image.fromarray(rgb).save(buf, "JPEG", quality=JPEG_QUALITY)
        return bridges.pack_frame(seq, t_ns, self.width, self.height, self.intrinsics, pose,
                                  buf.getvalue(), depth_mm.astype("<u2").tobytes())

    def close(self):
        self._r.close()
