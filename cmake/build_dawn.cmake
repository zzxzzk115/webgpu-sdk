# Builds Dawn from source as one static library and installs it into OUT_DIR, laid out like a release:
#   include/          Dawn's public headers (include/webgpu/webgpu.h is the standard API)
#   lib/              webgpu_dawn.lib (MSVC /MT) and webgpu_dawnd.lib (MSVC /MTd), or libwebgpu_dawn.a
#   licenses/         the license file of Dawn and of every dependency compiled into the library
#   SOURCES.txt       repository and commit of Dawn and of every dependency
#   stamp.txt         what was built, so a configure with the same inputs reuses it
#
# Run in script mode by external/dawn/CMakeLists.txt:
#   cmake -DDAWN_COMMIT=<sha> -DWORK_DIR=<dir> -DOUT_DIR=<dir> -DSTAMP_FILE=<file> -DGENERATOR=<name>
#         -DMSVC_DEBUG_RUNTIME=ON|OFF [-DGENERATOR_TOOLSET=<toolset>] [-D<toolchain variable>=<value>...]
#         -P build_dawn.cmake
# The toolchain variables are the parent build's compiler, flags and sysroot settings; see _toolchain_vars below.
cmake_minimum_required(VERSION 3.22)

foreach(_var DAWN_COMMIT WORK_DIR OUT_DIR STAMP_FILE GENERATOR MSVC_DEBUG_RUNTIME)
	if (NOT DEFINED ${_var})
		message(FATAL_ERROR "build_dawn.cmake: ${_var} is not set")
	endif()
endforeach()

find_program(GIT_EXECUTABLE git REQUIRED)
# Dawn generates its API sources with Python and the bundled Jinja2.
find_program(PYTHON_EXECUTABLE NAMES python3 python REQUIRED)

function(run_checked DESCRIPTION WORKING_DIR)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${WORKING_DIR}"
		RESULT_VARIABLE _result
	)
	if (NOT _result EQUAL 0)
		message(FATAL_ERROR "build_dawn.cmake: ${DESCRIPTION} failed (${_result})")
	endif()
endfunction()

# A shallow fetch of exactly one commit.
function(fetch_commit DIR URL COMMIT)
	file(MAKE_DIRECTORY "${DIR}")
	run_checked("git init ${DIR}" "${DIR}" "${GIT_EXECUTABLE}" init --quiet)
	run_checked("fetching ${URL} at ${COMMIT}" "${DIR}"
		"${GIT_EXECUTABLE}" -c core.autocrlf=false fetch --quiet --depth 1 "${URL}" "${COMMIT}")
	run_checked("checking out ${COMMIT}" "${DIR}"
		"${GIT_EXECUTABLE}" -c core.autocrlf=false -c advice.detachedHead=false checkout --quiet FETCH_HEAD)
endfunction()

set(_dawn "${WORK_DIR}/dawn")
file(REMOVE_RECURSE "${WORK_DIR}" "${OUT_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(_dawn_url "https://dawn.googlesource.com/dawn")
message(STATUS "Dawn: fetching ${DAWN_COMMIT}")
fetch_commit("${_dawn}" "${_dawn_url}" "${DAWN_COMMIT}")
file(WRITE "${OUT_DIR}/SOURCES.txt" "dawn ${_dawn_url} ${DAWN_COMMIT}\n")
file(MAKE_DIRECTORY "${OUT_DIR}/licenses/dawn")
file(COPY "${_dawn}/LICENSE" DESTINATION "${OUT_DIR}/licenses/dawn")

# Only the dependencies this build compiles or runs, at the commits Dawn pins as submodules. Dawn's own
# tools/fetch_dawn_dependencies.py would also clone DXC, protobuf, glslang, googletest and others, which a static
# library with FXC, without tests, does not use. Each entry: submodule path, then its license file.
set(_deps
	"third_party/abseil-cpp" "LICENSE"
	"third_party/spirv-headers/src" "LICENSE"
	"third_party/spirv-tools/src" "LICENSE"
	"third_party/vulkan-headers/src" "LICENSE.md"
	"third_party/vulkan-utility-libraries/src" "LICENSE.md"
	"third_party/webgpu-headers/src" "LICENSE"
	# Build time only: Dawn's code generator.
	"third_party/jinja2" "LICENSE.rst"
	"third_party/markupsafe" "LICENSE"
)
list(LENGTH _deps _count)
math(EXPR _last "${_count} - 1")
foreach(_i RANGE 0 ${_last} 2)
	math(EXPR _j "${_i} + 1")
	list(GET _deps ${_i} _path)
	list(GET _deps ${_j} _license)
	execute_process(
		COMMAND "${GIT_EXECUTABLE}" ls-tree HEAD "${_path}"
		WORKING_DIRECTORY "${_dawn}"
		OUTPUT_VARIABLE _tree
		RESULT_VARIABLE _result
	)
	if (NOT _result EQUAL 0 OR NOT _tree MATCHES "^160000 commit ([0-9a-f]+)")
		message(FATAL_ERROR "build_dawn.cmake: Dawn ${DAWN_COMMIT} has no submodule at ${_path}")
	endif()
	set(_commit "${CMAKE_MATCH_1}")
	execute_process(
		COMMAND "${GIT_EXECUTABLE}" config --file .gitmodules --get "submodule.${_path}.url"
		WORKING_DIRECTORY "${_dawn}"
		OUTPUT_VARIABLE _url
		OUTPUT_STRIP_TRAILING_WHITESPACE
		RESULT_VARIABLE _result
	)
	if (NOT _result EQUAL 0 OR _url STREQUAL "")
		message(FATAL_ERROR "build_dawn.cmake: Dawn's .gitmodules has no URL for ${_path}")
	endif()
	message(STATUS "Dawn: fetching ${_path} at ${_commit}")
	fetch_commit("${_dawn}/${_path}" "${_url}" "${_commit}")
	string(REPLACE "third_party/" "" _name "${_path}")
	string(REPLACE "/src" "" _name "${_name}")
	file(APPEND "${OUT_DIR}/SOURCES.txt" "${_name} ${_url} ${_commit}\n")
	if (NOT EXISTS "${_dawn}/${_path}/${_license}")
		message(FATAL_ERROR "build_dawn.cmake: ${_path} has no ${_license}")
	endif()
	file(MAKE_DIRECTORY "${OUT_DIR}/licenses/${_name}")
	file(COPY "${_dawn}/${_path}/${_license}" DESTINATION "${OUT_DIR}/licenses/${_name}")
	# REUSE-style repositories keep the license texts their LICENSE file names in LICENSES/.
	if (IS_DIRECTORY "${_dawn}/${_path}/LICENSES")
		file(COPY "${_dawn}/${_path}/LICENSES" DESTINATION "${OUT_DIR}/licenses/${_name}")
	endif()
endforeach()
# Kept in Dawn's own tree rather than as a submodule, and compiled in: the RenderDoc in-application API header.
file(MAKE_DIRECTORY "${OUT_DIR}/licenses/renderdoc")
file(COPY "${_dawn}/third_party/renderdoc/LICENSE.md" DESTINATION "${OUT_DIR}/licenses/renderdoc")

# One static library with only the backends VRI asks for: D3D12 and Vulkan on Windows, Vulkan on Linux, Metal on
# macOS. D3D11, OpenGL, OpenGL ES and the Null backend are off.
set(_options
	-DDAWN_BUILD_MONOLITHIC_LIBRARY=STATIC
	-DBUILD_SHARED_LIBS=OFF
	-DDAWN_FETCH_DEPENDENCIES=OFF
	-DDAWN_ENABLE_INSTALL=ON
	-DDAWN_ENABLE_D3D11=OFF
	-DDAWN_ENABLE_DESKTOP_GL=OFF
	-DDAWN_ENABLE_OPENGLES=OFF
	-DDAWN_ENABLE_NULL=OFF
	-DDAWN_USE_GLFW=OFF
	-DDAWN_BUILD_SAMPLES=OFF
	-DDAWN_BUILD_TESTS=OFF
	-DDAWN_BUILD_BENCHMARKS=OFF
	-DDAWN_BUILD_PROTOBUF=OFF
	-DTINT_BUILD_TESTS=OFF
	-DTINT_BUILD_CMD_TOOLS=OFF
	-DTINT_BUILD_BENCHMARKS=OFF
	# Only needed to read SPIR-V shaders; this library takes WGSL.
	-DTINT_BUILD_SPV_READER=OFF
	# D3D12 compiles HLSL with FXC; DXC would add dxcompiler.dll to every program.
	-DDAWN_USE_BUILT_DXC=OFF
	# No C++20 module of the C++ wrapper; the library is used through the C API. Dawn's own check
	# (src/cmake/DawnCompilerChecks.cmake:55-79) passes with GCC 11, which compiles `export module` under -fmodules-ts,
	# but CMake cannot scan GCC 11's modules and stops at generate time on the dawncpp_module target.
	-DDAWN_SUPPORTS_CXX_MODULES=OFF
)
if (CMAKE_HOST_WIN32)
	list(APPEND _options -DDAWN_ENABLE_D3D12=ON -DDAWN_ENABLE_VULKAN=ON)
	# Load d3dcompiler_47.dll (FXC) and vulkan-1.dll from System32. Without this, Dawn loads them with
	# LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR from next to the program and from an empty path
	# (src/dawn/common/DynamicLib.cpp:90-97, src/dawn/native/Instance.cpp:333-341): Windows rejects the empty path with
	# error 87, so the system vulkan-1.dll is never found, and the build copies the Windows SDK's d3dcompiler_47.dll
	# next to the library for the program to ship (src/dawn/native/CMakeLists.txt:1108). Dawn notes that the system
	# FXC has functionality and heap corruption bugs on older Windows versions
	# (src/dawn/native/d3d/PlatformFunctions.cpp:106-110); this library requires Windows 10 or later anyway.
	list(APPEND _options -DDAWN_FORCE_SYSTEM_COMPONENT_LOAD=ON)
	# abseil sets its own MSVC runtime, MultiThreadedDLL unless this is ON (abseil-cpp/CMakeLists.txt:61-67), which
	# would leave abseil's objects /MD inside a /MT library and fail every /MT link with LNK2038.
	list(APPEND _options -DABSL_MSVC_STATIC_RUNTIME=ON)
elseif (CMAKE_HOST_APPLE)
	list(APPEND _options -DDAWN_ENABLE_METAL=ON -DDAWN_ENABLE_VULKAN=OFF)
else()
	list(APPEND _options -DDAWN_ENABLE_VULKAN=ON -DDAWN_USE_X11=ON -DDAWN_USE_WAYLAND=ON)
endif()

# The parent build's toolchain, as external/dawn/CMakeLists.txt passes it, so the library has the program's ABI.
set(_toolchain_vars CMAKE_C_COMPILER CMAKE_CXX_COMPILER CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_TOOLCHAIN_FILE
	CMAKE_OSX_SYSROOT CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_SYSROOT)
foreach(_var ${_toolchain_vars})
	if (DEFINED ${_var})
		list(APPEND _options "-D${_var}=${${_var}}")
	endif()
endforeach()
if (DEFINED GENERATOR_TOOLSET)
	list(APPEND _options -T "${GENERATOR_TOOLSET}")
endif()

# Builds one variant and copies its library to lib/<NAME>.
function(build_variant NAME BUILD_TYPE)
	set(_build "${WORK_DIR}/build-${NAME}")
	set(_install "${WORK_DIR}/install-${NAME}")
	message(STATUS "Dawn: configuring ${NAME} (${BUILD_TYPE} ${ARGN})")
	run_checked("configuring Dawn (${NAME})" "${WORK_DIR}"
		"${CMAKE_COMMAND}" -S "${_dawn}" -B "${_build}" -G "${GENERATOR}"
		"-DCMAKE_BUILD_TYPE=${BUILD_TYPE}" "-DCMAKE_INSTALL_PREFIX=${_install}"
		-DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_POLICY_DEFAULT_CMP0141=NEW
		# No debug information: the libraries stay a third of the size, and nobody steps into Dawn.
		-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=
		${_options} ${ARGN})
	# An explicit job count: without one, `--parallel` gives Make a bare -j, which starts every compile at once
	# (CMake Source/cmGlobalUnixMakefileGenerator3.cxx), and Dawn's hundreds of compiles then swap a small machine
	# for hours.
	cmake_host_system_information(RESULT _jobs QUERY NUMBER_OF_LOGICAL_CORES)
	message(STATUS "Dawn: building ${NAME} with ${_jobs} jobs")
	run_checked("building Dawn (${NAME})" "${WORK_DIR}"
		"${CMAKE_COMMAND}" --build "${_build}" --config "${BUILD_TYPE}" --parallel ${_jobs})
	run_checked("installing Dawn (${NAME})" "${WORK_DIR}"
		"${CMAKE_COMMAND}" --install "${_build}" --config "${BUILD_TYPE}")
	if (CMAKE_HOST_WIN32)
		set(_lib "${_install}/lib/webgpu_dawn.lib")
		set(_out "${OUT_DIR}/lib/${NAME}.lib")
	else()
		set(_lib "${_install}/lib/libwebgpu_dawn.a")
		set(_out "${OUT_DIR}/lib/lib${NAME}.a")
	endif()
	if (NOT EXISTS "${_lib}")
		message(FATAL_ERROR "build_dawn.cmake: the ${NAME} build installed no ${_lib}")
	endif()
	file(COPY_FILE "${_lib}" "${_out}")
	if (NOT EXISTS "${OUT_DIR}/include")
		file(COPY "${_install}/include" DESTINATION "${OUT_DIR}")
	endif()
endfunction()

file(MAKE_DIRECTORY "${OUT_DIR}/lib")
if (CMAKE_HOST_WIN32)
	build_variant(webgpu_dawn Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded)
	if (MSVC_DEBUG_RUNTIME)
		# A Debug configuration with optimization: a Release configuration with /MTd is not possible, because
		# ABSL_MSVC_STATIC_RUNTIME picks MultiThreaded$<$<CONFIG:Debug>:Debug> by configuration
		# (abseil-cpp/CMakeLists.txt:64-65) and would give abseil /MT inside an /MTd library. Dawn's assertions stay on.
		build_variant(webgpu_dawnd Debug -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDebug
			-DCMAKE_C_FLAGS_DEBUG=/O2 -DCMAKE_CXX_FLAGS_DEBUG=/O2)
	endif()
else()
	build_variant(webgpu_dawn Release)
endif()

file(COPY_FILE "${STAMP_FILE}" "${OUT_DIR}/stamp.txt")
message(STATUS "Dawn: built into ${OUT_DIR}")
