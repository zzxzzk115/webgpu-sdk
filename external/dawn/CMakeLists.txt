# This file is part of the "Learn WebGPU for C++" book.
#   https://eliemichel.github.io/LearnWebGPU
# 
# MIT License
# Copyright (c) 2022-2025 Elie Michel and the wgpu-native authors
# 
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
# 
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
# 
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

# Dawn, Google's WebGPU implementation, built from source as one static library by cmake/build_dawn.cmake, at the
# commit in dawn-commit.txt. The release packages carry the result; there is no precompiled download.
#
# dawn-commit.txt is the Dawn of Emscripten 7.0.1's emdawnwebgpu port (Dawn release v20261105.214757, branch
# chromium/8147), so native and browser WebGPU share one generation: immediates (wgpuRenderPassEncoderSetImmediates,
# WGPUPipelineLayoutDescriptor.immediateSize) and Tint's `requires immediate_address_space`.

if (NOT WEBGPU_BUILD_FROM_SOURCE)
	message(FATAL_ERROR "Dawn: only the source build is supported (WEBGPU_BUILD_FROM_SOURCE=ON); the webgpu-sdk "
		"release packages carry its result")
endif()
if (NOT WEBGPU_LINK_TYPE STREQUAL "STATIC")
	message(FATAL_ERROR "Dawn: it is built as one static library; set WEBGPU_LINK_TYPE=STATIC")
endif()

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/dawn-commit.txt" DAWN_COMMIT LIMIT_COUNT 1)

set(DAWN_DIST_DIR "${CMAKE_BINARY_DIR}/dawn-dist" CACHE PATH "\
	Where the Dawn source build is placed: include/, lib/, licenses/ and SOURCES.txt.")
option(WEBGPU_DAWN_MSVC_DEBUG_RUNTIME "\
	MSVC: also build webgpu_dawnd.lib for the /MTd runtime, besides webgpu_dawn.lib for /MT." OFF)

if (CMAKE_CROSSCOMPILING)
	message(FATAL_ERROR "Dawn: the source build compiles for the host; build on a host of the target system")
endif()
if (CMAKE_GENERATOR_PLATFORM)
	message(FATAL_ERROR "Dawn: a generator platform (-A) is not passed on to the Dawn build; configure with Ninja "
		"or with the generator's default platform")
endif()

# Dawn is built for the host architecture only; a macOS build for another architecture, or a universal one, would
# import a library that does not match it.
if (APPLE AND CMAKE_OSX_ARCHITECTURES AND NOT CMAKE_OSX_ARCHITECTURES STREQUAL CMAKE_HOST_SYSTEM_PROCESSOR)
	message(FATAL_ERROR "Dawn: the source build compiles for the host architecture "
		"(${CMAKE_HOST_SYSTEM_PROCESSOR}); CMAKE_OSX_ARCHITECTURES='${CMAKE_OSX_ARCHITECTURES}' is not supported")
endif()

file(SHA256 "${PROJECT_SOURCE_DIR}/cmake/build_dawn.cmake" _script_hash)
set(_stamp "dawn ${DAWN_COMMIT}\nscript ${_script_hash}\ngenerator ${CMAKE_GENERATOR}\n")
if (MSVC)
	string(APPEND _stamp "msvc debug runtime ${WEBGPU_DAWN_MSVC_DEBUG_RUNTIME}\n")
endif()

# The Dawn build is a separate configure, so it would otherwise pick the default compiler: the compiler and the C/C++
# flags (-stdlib, sysroot, sanitizers) decide the ABI the program links against. Only values the parent has are passed.
# Visual Studio generators choose the compiler by toolset (-T), not by path. Linker flags do not apply to a static
# library.
set(_toolchain_vars CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_TOOLCHAIN_FILE CMAKE_OSX_SYSROOT CMAKE_OSX_DEPLOYMENT_TARGET
	CMAKE_SYSROOT)
if (NOT CMAKE_GENERATOR MATCHES "^Visual Studio")
	list(APPEND _toolchain_vars CMAKE_C_COMPILER CMAKE_CXX_COMPILER)
endif()
set(_toolchain_args)
foreach(_var ${_toolchain_vars})
	if (NOT "${${_var}}" STREQUAL "")
		list(APPEND _toolchain_args "-D${_var}=${${_var}}")
		string(APPEND _stamp "${_var} ${${_var}}\n")
	endif()
endforeach()
if (CMAKE_GENERATOR_TOOLSET)
	list(APPEND _toolchain_args "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}")
	string(APPEND _stamp "generator toolset ${CMAKE_GENERATOR_TOOLSET}\n")
endif()

set(_built_stamp)
if (EXISTS "${DAWN_DIST_DIR}/stamp.txt")
	file(READ "${DAWN_DIST_DIR}/stamp.txt" _built_stamp)
endif()

if (_built_stamp STREQUAL _stamp)
	message(STATUS "Dawn: reusing the source build in '${DAWN_DIST_DIR}'")
else()
	message(STATUS "Dawn: building ${DAWN_COMMIT} from source into '${DAWN_DIST_DIR}'")
	file(WRITE "${CMAKE_BINARY_DIR}/dawn-stamp.txt" "${_stamp}")
	execute_process(
		COMMAND "${CMAKE_COMMAND}"
			"-DDAWN_COMMIT=${DAWN_COMMIT}"
			"-DWORK_DIR=${CMAKE_BINARY_DIR}/dawn-src"
			"-DOUT_DIR=${DAWN_DIST_DIR}"
			"-DSTAMP_FILE=${CMAKE_BINARY_DIR}/dawn-stamp.txt"
			"-DGENERATOR=${CMAKE_GENERATOR}"
			"-DMSVC_DEBUG_RUNTIME=${WEBGPU_DAWN_MSVC_DEBUG_RUNTIME}"
			${_toolchain_args}
			-P "${PROJECT_SOURCE_DIR}/cmake/build_dawn.cmake"
		RESULT_VARIABLE _result
	)
	if (NOT _result EQUAL 0)
		message(FATAL_ERROR "Dawn: the source build failed")
	endif()
endif()

# The library is imported directly rather than through the DawnConfig.cmake that Dawn installs: that file names
# Threads::Threads in the library's link interface without finding the Threads package, so a consumer that does not
# call find_package(Threads) first fails to configure. Finding Threads here is a local correction of Dawn's output,
# not a change to Dawn.
find_package(Threads REQUIRED)

if (WIN32)
	set(_lib "${DAWN_DIST_DIR}/lib/webgpu_dawn.lib")
	set(_debug_lib "${DAWN_DIST_DIR}/lib/webgpu_dawnd.lib")
else()
	set(_lib "${DAWN_DIST_DIR}/lib/libwebgpu_dawn.a")
	set(_debug_lib)
endif()

add_library(webgpu STATIC IMPORTED GLOBAL)
set_target_properties(webgpu PROPERTIES
	IMPORTED_LOCATION "${_lib}"
	INTERFACE_INCLUDE_DIRECTORIES "${DAWN_DIST_DIR}/include"
	INTERFACE_COMPILE_DEFINITIONS WEBGPU_BACKEND_DAWN
	# C programs that link it need the C++ linker and runtime.
	IMPORTED_LINK_INTERFACE_LANGUAGES CXX
)
# What Dawn's own targets link (src/dawn/native/CMakeLists.txt:301-304 and :582-590); d3d12.dll, dxgi.dll,
# d3dcompiler_47.dll, vulkan-1.dll and libvulkan.so are loaded at run time. onecore_apiset limits programs to
# Windows 10 and later.
if (WIN32)
	target_link_libraries(webgpu INTERFACE user32 onecore_apiset dxguid)
elseif (APPLE)
	target_link_libraries(webgpu INTERFACE Threads::Threads "-framework Cocoa" "-framework IOKit"
		"-framework Foundation" "-framework IOSurface" "-framework QuartzCore" "-framework Metal")
else()
	target_link_libraries(webgpu INTERFACE Threads::Threads ${CMAKE_DL_LIBS})
endif()

if (_debug_lib AND EXISTS "${_debug_lib}")
	install(FILES "${_debug_lib}" DESTINATION lib)
	# The same library for programs on the /MTd runtime.
	add_library(webgpu_debug_runtime STATIC IMPORTED GLOBAL)
	set_target_properties(webgpu_debug_runtime PROPERTIES
		IMPORTED_LOCATION "${_debug_lib}"
		INTERFACE_INCLUDE_DIRECTORIES "${DAWN_DIST_DIR}/include"
		INTERFACE_COMPILE_DEFINITIONS WEBGPU_BACKEND_DAWN
		IMPORTED_LINK_INTERFACE_LANGUAGES CXX
	)
	target_link_libraries(webgpu_debug_runtime INTERFACE user32 onecore_apiset dxguid)
endif()
install(DIRECTORY "${DAWN_DIST_DIR}/licenses/" DESTINATION licenses/dawn)
install(FILES "${DAWN_DIST_DIR}/SOURCES.txt" DESTINATION licenses/dawn)

# Dawn is linked statically: there is no dll/so/dylib to copy next to the program.
function(target_copy_webgpu_binaries Target)
endfunction()
