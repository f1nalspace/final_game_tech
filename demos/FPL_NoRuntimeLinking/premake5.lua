project "FPL_NoRuntimeLinking"
	kind "WindowedApp"
	
	language "C++"
	cppdialect "C++11"
	
	includedirs { "../dependencies/vulkan/include/" }
	
	files { "fpl_noruntimelinking.cpp" }
	
	-- FPL reads the display modes under XWayland from libdrm, make links it when X11 and libdrm are installed for the target, otherwise FPL_NO_X11_DRM leaves it out
	makesettings [[
# libdrm for the display modes under XWayland, only with X11 and libdrm for the target architecture
ifneq (,$(findstring linux,$(config))$(findstring unix,$(config)))
    ifneq (,$(findstring x86,$(config)))
        DRM_PROBE_FLAGS := -m32
    else ifneq (,$(findstring x64,$(config)))
        DRM_PROBE_FLAGS := -m64
    endif
    DRM_X11_LIBRARY := $(shell $(CXX) $(DRM_PROBE_FLAGS) -print-file-name=libX11.so)
    DRM_LIBRARY := $(shell $(CXX) $(DRM_PROBE_FLAGS) -print-file-name=libdrm.so)
    ifeq ($(DRM_X11_LIBRARY),libX11.so)
        DEFINES += -DFPL_NO_X11_DRM
    else ifeq ($(DRM_LIBRARY),libdrm.so)
        DEFINES += -DFPL_NO_X11_DRM
    else
        LIBS += -ldrm
    endif
endif
]]

	filter "system:windows"
		libdirs { "../dependencies/vulkan/lib/%{cfg.platform}/" }
		links { "opengl32", "dsound", "xinput", "vulkan-1", "ws2_32", "iphlpapi", "ole32" }
		
	filter "system:bsd or system:linux"
		local openGLLibPath = os.findlib("GL")
		local vulkanLibPath = os.findlib("vulkan")
		local alsaLibPath = os.findlib("asound")
		local x11LibPath = os.findlib("X11")
		local pulseLibPath = os.findlib("pulse")
		libdirs { openGLLibPath, vulkanLibPath, alsaLibPath, x11LibPath }
		links { "m", "pthread", "GL", "vulkan", "asound", "X11", "Xrandr", "Xinerama", "Xi", "Xext" }
		-- FPL enables the PulseAudio backend by itself when the headers are installed, then the library is needed as well
		if pulseLibPath then
			links { "pulse" }
		end