#pragma once

#include <EGL/egl.h>

EGLBoolean acm_initialize_egl(EGLDisplay display, EGLint *major, EGLint *minor);
void acm_register_simulation_thread();
