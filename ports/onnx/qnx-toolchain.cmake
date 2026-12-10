# CMake toolchain file for ONNX Runtime on QNX SDP 8.0 (qcc 12.2). Used by ports/onnx/build.sh.
#
# It is the MuJoCo port's toolchain file (ports/mujoco-qnx/qnx-toolchain.cmake: compilers, qcc
# variants, -D_QNX_SOURCE, find-root rules) plus the few things ONNX Runtime asks of a target.
# Select with  -DWFS_QNX_ARCH=x86_64|aarch64le   -DWFS_QNX_CXXLIB=cxx|gpp
# The SDP environment must be sourced first (. ~/qnx800/qnxsdp-env.sh).

include(${CMAKE_CURRENT_LIST_DIR}/../mujoco-qnx/qnx-toolchain.cmake)

# ONNX Runtime's own CMake already knows CMAKE_SYSTEM_PROCESSOR "x86_64" and "aarch64".
# Nothing else is set here on purpose: every deviation from upstream is a patch under
# ports/onnx/patches/ or a -D flag in build.sh, so that README.md can list all of them.
