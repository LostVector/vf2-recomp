#include <stddef.h>
#include <string.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

EGLDisplay eglGetCurrentDisplay(void) { return (EGLDisplay)1; }

const char *eglQueryString(EGLDisplay display, EGLint name)
{
    return name == EGL_EXTENSIONS ? "EGL_KHR_fence_sync" : "qualification fixture";
}

static EGLSyncKHR create_fence(EGLDisplay display, EGLenum type, const EGLint *attributes)
{
    return (EGLSyncKHR)1;
}

static EGLBoolean destroy_fence(EGLDisplay display, EGLSyncKHR sync) { return EGL_TRUE; }

static EGLint wait_fence(EGLDisplay display, EGLSyncKHR sync, EGLint flags, EGLTimeKHR timeout)
{
    return EGL_CONDITION_SATISFIED_KHR;
}

static EGLBoolean fence_status(EGLDisplay display, EGLSyncKHR sync, EGLint name, EGLint *value)
{
    *value = EGL_SIGNALED_KHR;
    return EGL_TRUE;
}

static void attach_msaa(unsigned target, unsigned attachment, unsigned texture_target,
                        unsigned texture, int level, int samples) {}
static void storage_msaa(unsigned target, int samples, unsigned format, int width, int height) {}

__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name)
{
    if (!strcmp(name, "eglCreateSyncKHR")) return (__eglMustCastToProperFunctionPointerType)create_fence;
    if (!strcmp(name, "eglDestroySyncKHR")) return (__eglMustCastToProperFunctionPointerType)destroy_fence;
    if (!strcmp(name, "eglClientWaitSyncKHR")) return (__eglMustCastToProperFunctionPointerType)wait_fence;
    if (!strcmp(name, "eglGetSyncAttribKHR")) return (__eglMustCastToProperFunctionPointerType)fence_status;
    if (!strcmp(name, "glFramebufferTexture2DMultisampleEXT"))
        return (__eglMustCastToProperFunctionPointerType)attach_msaa;
    if (!strcmp(name, "glRenderbufferStorageMultisampleEXT"))
        return (__eglMustCastToProperFunctionPointerType)storage_msaa;
    return NULL;
}

EGLBoolean eglSwapBuffers(EGLDisplay display, EGLSurface surface) { return EGL_TRUE; }

void glReadPixels(int x, int y, int width, int height, unsigned format, unsigned type, void *output)
{
    unsigned char *pixel = output;
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            *pixel++ = column % 256;
            *pixel++ = row % 256;
            *pixel++ = 128;
            *pixel++ = 255;
        }
    }
}

void glGetFramebufferAttachmentParameteriv(unsigned target, unsigned attachment,
                                           unsigned name, int *value)
{
    *value = name == 0x8D6C ? 4 : 0; /* GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_SAMPLES_EXT */
}
