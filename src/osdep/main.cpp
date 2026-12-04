#include "sysdeps.h"
#include <SDL3/SDL_main.h>
#if defined(__unix__) && !defined(__ANDROID__)
#include <cstdlib>
#endif

#ifdef AMIBERRY_NATIVE_APPLE_UI
/* Implemented in apple/Shared/AmiberryNativeUI.swift via @_cdecl and linked
 * in from the amiberry_native_ui Swift static library. Calling it at startup
 * proves the mixed Swift/C++ link in both directions: C++ calls Swift, and
 * the Swift side calls the C settings API. */
extern "C" int amiberry_native_ui_startup_log(void);
#endif
#ifdef AMIBERRY_NATIVE_WINDOWS_UI
#include "windows/settings_bridge.h"
#endif

int amiberry_main(int argc, char* argv[]);

int main(int argc, char* argv[])
{
#if defined(__unix__) && !defined(__ANDROID__)
	// With the CPU thread running, the MiniGL/ogles plugin makes its EGL
	// context current on that thread while SDL's GLX context stays current on
	// this one. NVIDIA's GLX driver patches libglvnd's entry points, and
	// libglvnd will not hand them to another vendor while a context is
	// current on another thread, so the plugin's eglMakeCurrent fails (#2792).
	// libglvnd reads this once, at the first make-current; a value the user
	// set is kept.
	setenv("__GLVND_DISALLOW_PATCHING", "1", 0);
#endif
#ifdef AMIBERRY_NATIVE_APPLE_UI
	amiberry_native_ui_startup_log();
#endif
	const int result = amiberry_main(argc, argv);
#ifdef AMIBERRY_NATIVE_WINDOWS_UI
	windows_native_shutdown_bridge();
#endif
	return result;
}
