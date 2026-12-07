# Checks that need a built WebGPU implementation; see each program's header.

if (WEBGPU_BACKEND_U STREQUAL "WGPU")
	add_executable(wgpu_rows_per_image_3d wgpu-native/rows_per_image_3d.cpp)
	target_link_libraries(wgpu_rows_per_image_3d PRIVATE webgpu)
	target_compile_features(wgpu_rows_per_image_3d PRIVATE cxx_std_17)
	target_copy_webgpu_binaries(wgpu_rows_per_image_3d)
endif()

if (WEBGPU_BACKEND_U STREQUAL "DAWN")
	add_executable(dawn_smoke dawn/smoke.cpp)
	target_link_libraries(dawn_smoke PRIVATE webgpu)
	target_compile_features(dawn_smoke PRIVATE cxx_std_17)
	# webgpu_dawn.lib is built for the static release runtime.
	set_property(TARGET dawn_smoke PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)

	if (TARGET webgpu_debug_runtime)
		# The same check against webgpu_dawnd.lib, as a program on the static debug runtime.
		add_executable(dawn_smoke_mtd dawn/smoke.cpp)
		target_link_libraries(dawn_smoke_mtd PRIVATE webgpu_debug_runtime)
		target_compile_features(dawn_smoke_mtd PRIVATE cxx_std_17)
		# /MTd defines _DEBUG, so the program's _ITERATOR_DEBUG_LEVEL matches the library's.
		set_property(TARGET dawn_smoke_mtd PROPERTY MSVC_RUNTIME_LIBRARY MultiThreadedDebug)
	endif()
endif()
