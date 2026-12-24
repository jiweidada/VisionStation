include("${CMAKE_CURRENT_LIST_DIR}/CameraSDKTargets.cmake")
get_filename_component(CameraSDK_RUNTIME_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../bin" ABSOLUTE)
function(camerasdk_copy_runtime target)
  file(GLOB _dlls "${CameraSDK_RUNTIME_DIR}/*.dll")
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_dlls} "$<TARGET_FILE_DIR:${target}>"
    VERBATIM)
endfunction()
