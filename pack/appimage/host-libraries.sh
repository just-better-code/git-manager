# ABI provided by the operating system (Ubuntu 24.04 or newer).
# Do not ship glibc, the C/C++ runtime, or hardware-dependent graphics drivers.
# The host's GPU driver must use the host's libGL/EGL and C++ runtime.
is_host_library() {
    case "$1" in
        linux-vdso.so.*|ld-linux-x86-64.so.2|ld-linux-aarch64.so.1|libc.so.6|libm.so.6|libmvec.so.1|libpthread.so.0|libdl.so.2|librt.so.1|libresolv.so.2|libutil.so.1|libanl.so.1|libBrokenLocale.so.1|libnss_*.so.2|libgcc_s.so.1|libstdc++.so.6|libGL.so.1|libGLX.so.0|libGLdispatch.so.0|libEGL.so.1|libOpenGL.so.0|libGLX_mesa.so.0|libEGL_mesa.so.0|libglapi.so.0|libdrm.so.2|libgbm.so.1|libvulkan.so.1)
            return 0 ;;
        *) return 1 ;;
    esac
}
