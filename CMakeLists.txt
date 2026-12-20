cmake_minimum_required(VERSION 3.21)
project(VisionStation LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# 本地 Windows SDK，Debug 和 Release 分别使用匹配的运行库。
set(opencv_root "${CMAKE_CURRENT_SOURCE_DIR}/third_party/opencv")
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND EXISTS "${opencv_root}/include/opencv2/core.hpp")
    set(opencv_lib "${opencv_root}/lib/x64-win64")
    set(opencv_bin "${opencv_root}/bin/x64-win64")
    add_library(OpenCVWorld SHARED IMPORTED)
    set_target_properties(OpenCVWorld PROPERTIES
        IMPORTED_IMPLIB "${opencv_lib}/opencv_world4120.lib"
        IMPORTED_LOCATION "${opencv_bin}/opencv_world4120.dll"
        IMPORTED_IMPLIB_DEBUG "${opencv_lib}/opencv_world4120d.lib"
        IMPORTED_LOCATION_DEBUG "${opencv_bin}/opencv_world4120d.dll"
        INTERFACE_INCLUDE_DIRECTORIES "${opencv_root}/include")
    set(OpenCV_LIBS OpenCVWorld)
else()
    find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs)
endif()

add_library(TrayDetection STATIC
    algorithms/Image.h
    algorithms/electronics/Inspection.h
    algorithms/electronics/Features.h
    algorithms/electronics/Inspection.cpp
    algorithms/electronics/BoardInspection.cpp
    algorithms/electronics/LeadInspection.cpp
    algorithms/tray_missing_parts/TrayDetector.h
    algorithms/tray_missing_parts/TrayDetector.cpp
    algorithms/tray_missing_parts/SlotMarking.cpp)
target_include_directories(TrayDetection PUBLIC algorithms)
target_link_libraries(TrayDetection PRIVATE ${OpenCV_LIBS})

add_library(ImageIO STATIC src/execution/image/ImageIO.h src/execution/image/ImageIO.cpp)
target_include_directories(ImageIO PUBLIC src)
target_link_libraries(ImageIO PUBLIC TrayDetection PRIVATE ${OpenCV_LIBS})

function(add_vision_executable name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ImageIO)
    if(TARGET OpenCVWorld)
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:OpenCVWorld>" "$<TARGET_FILE_DIR:${name}>" VERBATIM)
    endif()
endfunction()

add_library(BatchManager STATIC src/batch/BatchManager.h src/batch/BatchManager.cpp
    src/batch/ElectronicBatch.cpp
    src/execution/storage/BatchStorage.h src/execution/storage/BatchStorage.cpp)
target_link_libraries(BatchManager PUBLIC ImageIO)
add_vision_executable(VisionStationCli src/main.cpp)
target_link_libraries(VisionStationCli PRIVATE BatchManager ${OpenCV_LIBS})
set(samples "${CMAKE_CURRENT_SOURCE_DIR}/tests/samples/tray_missing_parts")
option(BUILD_UI "Build the Qt Widgets workstation" ON)
if(BUILD_UI)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets SerialBus Network SerialPort
        PATHS "D:/Qt6/6.5.3/msvc2019_64")
    # 联机与手动调试共用寄存器协议。只有界面及其测试需要 Qt。
    get_filename_component(capture_root "${CMAKE_CURRENT_SOURCE_DIR}/../FirstCamera/captures" ABSOLUTE)
    add_library(StationLink STATIC
        src/ui/PlcProtocol.h src/ui/PlcProtocol.cpp
        src/ui/PlcClient.h src/ui/PlcClient.cpp
        src/ui/ManualDialog.h src/ui/ManualDialog.cpp)
    set_target_properties(StationLink PROPERTIES AUTOMOC ON)
    target_compile_definitions(StationLink PRIVATE CAPTURE_ROOT="${capture_root}")
    target_link_libraries(StationLink PUBLIC BatchManager Qt6::Widgets Qt6::SerialBus Qt6::Network Qt6::SerialPort)

    add_vision_executable(VisionStation src/ui/main.cpp)
    target_sources(VisionStation PRIVATE
        src/ui/StationWindow.h src/ui/StationWindow.cpp
        src/ui/ImageViewer.h src/ui/ImageViewer.cpp
        src/ui/TrayMap.h src/ui/TrayMap.cpp
        src/ui/ProductDialog.h src/ui/ProductDialog.cpp
        src/ui/ElectronicPanel.cpp
        src/ui/BatchWorker.h src/ui/BatchWorker.cpp)
    set_target_properties(VisionStation PROPERTIES AUTOMOC ON WIN32_EXECUTABLE ON)
    target_compile_definitions(VisionStation PRIVATE SAMPLE_DIR="${samples}"
        ELECTRONIC_SAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/tests/samples/electronics")
    target_link_libraries(VisionStation PRIVATE StationLink)
    configure_file(recipes/tray_4/webots_full.png "${CMAKE_CURRENT_BINARY_DIR}/webots_full.png" COPYONLY)
    if(WIN32)
        add_custom_command(TARGET VisionStation POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE:Qt6::Gui>" "$<TARGET_FILE:Qt6::Widgets>"
                "$<TARGET_FILE:Qt6::SerialBus>" "$<TARGET_FILE:Qt6::Network>" "$<TARGET_FILE:Qt6::SerialPort>"
                "$<TARGET_FILE_DIR:VisionStation>"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VisionStation>/platforms"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
                "$<TARGET_FILE_DIR:VisionStation>/platforms" VERBATIM)
    endif()
endif()
foreach(name tray_001 tray_004)
    if(EXISTS "${samples}/${name}.png")
        configure_file("${samples}/${name}.png" "${CMAKE_CURRENT_BINARY_DIR}/${name}.png" COPYONLY)
    endif()
endforeach()

include(CTest)
if(BUILD_TESTING)
    if(BUILD_UI)
        target_compile_definitions(VisionStation PRIVATE VISION_ACCEPTANCE=1)
        target_include_directories(VisionStation PRIVATE tests)
    endif()
    set(electronics_samples "${CMAKE_CURRENT_SOURCE_DIR}/tests/samples/electronics")
    if(EXISTS "${electronics_samples}/pico/tray_001/slot_01.png")
        add_vision_executable(ElectronicBatchTest tests/ElectronicBatchTest.cpp)
        target_link_libraries(ElectronicBatchTest PRIVATE BatchManager)
        add_test(NAME complete_tray_handoff COMMAND ElectronicBatchTest
            "${electronics_samples}" "${CMAKE_CURRENT_BINARY_DIR}/batch-tests/handoff")
        if(BUILD_UI)
            add_test(NAME ui_tray_review COMMAND VisionStation --ui-test --check-review)
            set_tests_properties(ui_tray_review PROPERTIES TIMEOUT 90)
            if(NOT WIN32)
                set_tests_properties(ui_tray_review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            endif()
        endif()
        foreach(product pico charger soic16 lqfp48)
            foreach(mode defect measure both)
                if(BUILD_UI)
                    add_test(NAME ui_${product}_${mode} COMMAND VisionStation --ui-test --product ${product} --mode ${mode})
                    set_tests_properties(ui_${product}_${mode} PROPERTIES TIMEOUT 90)
                    if(NOT WIN32)
                        set_tests_properties(ui_${product}_${mode} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
                    endif()
                endif()
            endforeach()
        endforeach()
    endif()
    if(BUILD_UI)
        # 只构造寄存器数据，离线验证批次交接和手动命令。
        add_executable(PlcProtocolTest tests/PlcProtocolTest.cpp)
        target_link_libraries(PlcProtocolTest PRIVATE StationLink)
        add_dependencies(PlcProtocolTest VisionStation)
        add_test(NAME plc_register_contract COMMAND PlcProtocolTest)

        # 下发仿真动作，只在指定独立测试工位时显式构建运行。
        add_executable(ManualDialogTest EXCLUDE_FROM_ALL tests/ManualDialogTest.cpp)
        target_link_libraries(ManualDialogTest PRIVATE StationLink)
        add_dependencies(ManualDialogTest VisionStation)
    endif()
    add_vision_executable(SlotMarkingTest tests/SlotMarkingTest.cpp)
    add_test(NAME slot_marking_16_patterns COMMAND SlotMarkingTest)
    if(EXISTS "${samples}/tray_004.png" AND EXISTS "${samples}/tray_001.png")
        add_vision_executable(BatchTest tests/BatchTest.cpp)
        target_link_libraries(BatchTest PRIVATE BatchManager)
        add_test(NAME batch_bad_image_and_stop COMMAND BatchTest "${samples}" "${CMAKE_CURRENT_BINARY_DIR}/batch-tests")
        add_test(NAME read_sample COMMAND VisionStationCli --read-only)
        set_tests_properties(read_sample PROPERTIES PASS_REGULAR_EXPRESSION "640 x 480")
        add_test(NAME opencv_tray_004 COMMAND VisionStationCli "${samples}/tray_004.png"
            "${samples}/tray_001.png" "${CMAKE_CURRENT_BINARY_DIR}/test_tray_004_marked.png")
        set_tests_properties(opencv_tray_004 PROPERTIES
            PASS_REGULAR_EXPRESSION "NG [|] count=2 [|] missing=\\[1,3\\]")
        add_test(NAME webots_trays COMMAND SlotMarkingTest "${samples}")
        if(BUILD_UI)
            add_test(NAME qt_batch_workflow COMMAND VisionStation --ui-test)
            set_tests_properties(qt_batch_workflow PROPERTIES TIMEOUT 45)
            if(NOT WIN32)
                set_tests_properties(qt_batch_workflow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            endif()
        endif()
        add_test(NAME serial_batch COMMAND VisionStationCli --batch "${samples}" "${samples}/tray_001.png"
            "${CMAKE_CURRENT_BINARY_DIR}/batch-tests/results")
        set_tests_properties(serial_batch PROPERTIES PASS_REGULAR_EXPRESSION "OK=1 NG=15 ERROR=0 SAVE_ERRORS=0")
    endif()
    add_test(NAME missing_image COMMAND VisionStationCli "${CMAKE_CURRENT_BINARY_DIR}/nonexistent/image.png")
    set_tests_properties(missing_image PROPERTIES WILL_FAIL TRUE)
endif()
