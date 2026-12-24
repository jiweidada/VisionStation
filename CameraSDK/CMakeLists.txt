cmake_minimum_required(VERSION 3.21)
project(CameraSDK VERSION 1.0.0 LANGUAGES CXX)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "The bundled Aravis runtime requires MSVC x64.")
endif()
set(ARAVIS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.deps/aravis" CACHE PATH "MSYS2 x64 UCRT Aravis root")
if(NOT EXISTS "${ARAVIS_ROOT}/include/aravis-0.8/arv.h")
  message(FATAL_ERROR "Run python tools/prepare.py or specify ARAVIS_ROOT")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(import_dir "${CMAKE_CURRENT_BINARY_DIR}/imports")
file(MAKE_DIRECTORY "${import_dir}")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/imports.py"
  "${CMAKE_LINKER}" "${CMAKE_AR}" "${ARAVIS_ROOT}" "${import_dir}" COMMAND_ERROR_IS_FATAL ANY)

add_library(CameraSDK SHARED src/Api.cpp src/Discovery.cpp src/Parameters.cpp src/Session.cpp src/Pixel.cpp)
add_library(CameraSDK::CameraSDK ALIAS CameraSDK)
# A host (e.g. Python) may have loaded a much older C++ runtime. Keep the
# camera's C++ objects and allocator inside this DLL behind the C ABI.
set_property(TARGET CameraSDK PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_features(CameraSDK PUBLIC cxx_std_17)
target_include_directories(CameraSDK PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>" "$<INSTALL_INTERFACE:include>")
target_include_directories(CameraSDK SYSTEM PRIVATE "${ARAVIS_ROOT}/include/aravis-0.8"
  "${ARAVIS_ROOT}/include/glib-2.0" "${ARAVIS_ROOT}/lib/glib-2.0/include" "${ARAVIS_ROOT}/include/libxml2")
target_compile_definitions(CameraSDK PRIVATE VSC_BUILD NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(CameraSDK PRIVATE /W4 /utf-8 /permissive- /EHsc)
target_link_libraries(CameraSDK PRIVATE ws2_32 "${import_dir}/libaravis-0.8-0.lib"
  "${import_dir}/libglib-2.0-0.lib" "${import_dir}/libgobject-2.0-0.lib")
set(runtime)
foreach(dep IN ITEMS libaravis-0.8-0 libglib-2.0-0 libgobject-2.0-0 libgio-2.0-0 libgmodule-2.0-0
        libffi-8 libiconv-2 libintl-8 libpcre2-8-0 libusb-1.0 libxml2-16 libz-1 zlib1)
  list(APPEND runtime "${ARAVIS_ROOT}/bin/${dep}.dll")
endforeach()
add_custom_command(TARGET CameraSDK POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${runtime} "$<TARGET_FILE_DIR:CameraSDK>" VERBATIM)
install(TARGETS CameraSDK EXPORT CameraSDKTargets RUNTIME DESTINATION bin ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
install(FILES ${runtime} DESTINATION bin)
install(DIRECTORY "${ARAVIS_ROOT}/licenses/" DESTINATION licenses OPTIONAL)
install(DIRECTORY examples/ DESTINATION examples)
install(FILES README.md TakePhoto.cmd DESTINATION .)
install(EXPORT CameraSDKTargets NAMESPACE CameraSDK:: DESTINATION lib/cmake/CameraSDK)
include(CMakePackageConfigHelpers)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/CameraSDKConfigVersion.cmake"
  VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
install(FILES cmake/CameraSDKConfig.cmake "${CMAKE_CURRENT_BINARY_DIR}/CameraSDKConfigVersion.cmake"
  DESTINATION lib/cmake/CameraSDK)
