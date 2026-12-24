cmake_minimum_required(VERSION 3.21)
project(VisionStation LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

include(CTest)
option(BUILD_UI "Build the Qt Widgets workstation" ON)
option(BUILD_COMMUNICATION_ONLY "Build only the PLC module and its protocol test" OFF)

function(copy_test_runtime target)
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:${target}> "$<TARGET_FILE_DIR:${target}>"
            COMMAND_EXPAND_LISTS VERBATIM)
    endif()
endfunction()

# 通信和检测共用产品编号及载盘规格。
add_library(ProductCatalog STATIC shared/Product.h shared/Product.cpp)
target_include_directories(ProductCatalog PUBLIC shared)

if(BUILD_UI OR BUILD_COMMUNICATION_ONLY)
    find_package(Qt6 6.5 REQUIRED COMPONENTS SerialBus Network SerialPort
        PATHS "D:/Qt6/6.5.3/msvc2019_64")
    get_filename_component(automationlab_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    set(capture_root "${automationlab_root}/simulation/ProductionLine/captures")
    add_library(StationLink STATIC
        src/recovery/RecoveryManager.cpp src/recovery/RecoveryManager.h
        src/communication/PlcProtocol.h src/communication/PlcProtocol.cpp
        src/communication/PlcClient.h src/communication/PlcClient.cpp)
    set_target_properties(StationLink PROPERTIES AUTOMOC ON)
    target_include_directories(StationLink PUBLIC src)
    target_compile_definitions(StationLink PRIVATE CAPTURE_ROOT="${capture_root}")
    target_link_libraries(StationLink PUBLIC ProductCatalog Qt6::Core Qt6::SerialBus)

    if(BUILD_TESTING)
        # 只构造寄存器数据，离线验证批次交接和手动命令。
        add_executable(PlcProtocolTest tests/PlcProtocolTest.cpp)
        target_link_libraries(PlcProtocolTest PRIVATE StationLink)
        copy_test_runtime(PlcProtocolTest)
        add_test(NAME plc_register_contract COMMAND PlcProtocolTest)
    endif()
endif()

# 单独验证通信模块时，无需配置 OpenCV 和 Qt Widgets。
if(BUILD_COMMUNICATION_ONLY)
    return()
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
target_link_libraries(TrayDetection PUBLIC ProductCatalog PRIVATE ${OpenCV_LIBS})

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

if(BUILD_UI)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Sql Svg)
    find_package(CameraSDK CONFIG REQUIRED PATHS "${automationlab_root}/sdk/CameraSDK/dist")
    add_library(StationTheme STATIC src/ui/Theme.h src/ui/Theme.cpp)
    target_include_directories(StationTheme PUBLIC src)
    target_link_libraries(StationTheme PUBLIC Qt6::Widgets PRIVATE Qt6::Svg)
    file(GLOB station_icons CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/icons/*.svg")
    qt_add_resources(StationTheme station_icons
        PREFIX "/station" BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/icons"
        FILES ${station_icons} "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/icons/LICENSE")
    include(cmake/MySqlDriver.cmake)
    add_library(StationConnection STATIC src/database/Connection.cpp src/database/Connection.h)
    target_include_directories(StationConnection PUBLIC src)
    target_link_libraries(StationConnection PUBLIC Qt6::Sql)
    target_compile_definitions(StationConnection PRIVATE AUTOMATIONLAB_ROOT="${automationlab_root}")
    if(WIN32)
        target_link_libraries(StationConnection PRIVATE Crypt32)
        add_dependencies(StationConnection StationMySqlDriver)
    endif()
    # 启动时无需依赖工作目录或另外安装 SQL 文件。
    set(schema "${CMAKE_CURRENT_SOURCE_DIR}/src/database/schema-v1.sql")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${schema}")
    file(READ "${schema}" schema_sql)
    configure_file(src/database/Schema.h.in generated/Schema.h @ONLY)
    add_library(StationDatabase STATIC
        src/database/RecipeStore.cpp src/database/RecipeStore.h
        src/database/Journal.cpp src/database/Journal.h
        src/database/RecoveryStore.cpp src/recovery/RecoveryRecord.h
        src/database/StationDatabase.h src/database/StationDatabase.cpp
        src/database/TrayResults.cpp src/database/ReportExport.cpp src/database/DatabaseQueue.h src/database/DatabaseQueue.cpp)
    target_include_directories(StationDatabase PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(StationDatabase PUBLIC BatchManager StationConnection)

    function(copy_sqlite_runtime target)
        if(WIN32)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/sqldrivers"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:Qt6::QSQLiteDriverPlugin>" "$<TARGET_FILE_DIR:${target}>/sqldrivers"
                VERBATIM)
        endif()
    endfunction()
    add_library(StationApplication STATIC
        src/camera/SlotCamera.h src/camera/SlotCamera.cpp
        src/application/StationRecovery.cpp
        src/application/StationController.h src/application/StationController.cpp
        src/application/StationBatch.cpp src/application/StationSorting.cpp src/application/StationPersistence.cpp
        src/application/BatchWorker.h src/application/BatchWorker.cpp)
    set_target_properties(StationApplication PROPERTIES AUTOMOC ON)
    target_link_libraries(StationApplication PUBLIC BatchManager Qt6::Gui PRIVATE StationLink StationDatabase CameraSDK::CameraSDK)

    add_library(ManualDialog STATIC src/ui/ManualDialog.h src/ui/ManualDialog.cpp)
    target_link_libraries(ManualDialog PUBLIC StationLink StationTheme)

    add_library(StationHistory STATIC
        src/database/HistoryRepository.h src/database/HistoryRepository.cpp
        src/ui/history/HistoryWindow.cpp src/ui/history/HistoryWindow.h src/ui/history/HistoryWidgets.h
        src/ui/history/ReviewPage.cpp src/ui/history/ReviewPage.h
        src/ui/ImageViewer.h src/ui/ImageViewer.cpp)
    set_target_properties(StationHistory PROPERTIES AUTOMOC ON)
    target_include_directories(StationHistory PUBLIC src)
    target_link_libraries(StationHistory PUBLIC ProductCatalog StationTheme PRIVATE StationConnection)

    add_library(StationTools STATIC src/application/Recheck.cpp src/application/Recheck.h
        src/ui/management/RecheckDialog.cpp src/ui/management/RecheckDialog.h
        src/ui/management/JournalWindow.cpp src/ui/management/JournalWindow.h
        src/ui/management/RecipeDialog.cpp src/ui/management/RecipeDialog.h)
    target_link_libraries(StationTools PUBLIC StationDatabase StationHistory)
    set_target_properties(StationTools PROPERTIES AUTOMOC ON)

    add_vision_executable(VisionStation src/ui/main.cpp)
    target_sources(VisionStation PRIVATE
        src/ui/StationManagement.cpp
        src/ui/StationRecovery.cpp
        src/ui/StationWindow.h src/ui/StationWindow.cpp src/ui/StationLayout.cpp
        src/ui/TrayMap.h src/ui/TrayMap.cpp
        src/ui/ProductDialog.h src/ui/ProductDialog.cpp
        src/ui/ElectronicPanel.cpp)
    set_target_properties(VisionStation PROPERTIES AUTOMOC ON WIN32_EXECUTABLE ON)
    target_compile_definitions(VisionStation PRIVATE SAMPLE_DIR="${samples}"
        ELECTRONIC_SAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/tests/samples/electronics")
    target_link_libraries(VisionStation PRIVATE StationApplication ManualDialog StationTools)
    copy_sqlite_runtime(VisionStation)
    camerasdk_copy_runtime(VisionStation)
    add_executable(StationData tools/StationData.cpp)
    target_link_libraries(StationData PRIVATE StationConnection)
    add_dependencies(StationData VisionStation)
    configure_file(recipes/tray_4/webots_full.png "${CMAKE_CURRENT_BINARY_DIR}/webots_full.png" COPYONLY)
    if(WIN32)
        add_custom_command(TARGET VisionStation POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE:Qt6::Gui>" "$<TARGET_FILE:Qt6::Widgets>" "$<TARGET_FILE:Qt6::Svg>"
                "$<TARGET_FILE:Qt6::SerialBus>" "$<TARGET_FILE:Qt6::Network>" "$<TARGET_FILE:Qt6::SerialPort>" "$<TARGET_FILE:Qt6::Sql>"
                "$<TARGET_FILE_DIR:VisionStation>"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VisionStation>/platforms"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VisionStation>/imageformats"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Qt6::QSvgPlugin>"
                "$<TARGET_FILE_DIR:VisionStation>/imageformats"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/icons/LICENSE"
                "$<TARGET_FILE_DIR:VisionStation>/LICENSE-Lucide.txt"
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

if(BUILD_TESTING)
    if(BUILD_UI)
        target_compile_definitions(VisionStation PRIVATE VISION_ACCEPTANCE=1)
        target_include_directories(VisionStation PRIVATE tests)
        add_executable(HistoryTest tests/HistoryTest.cpp)
        target_link_libraries(HistoryTest PRIVATE StationHistory StationDatabase)
        add_dependencies(HistoryTest VisionStation)
        add_test(NAME station_history COMMAND HistoryTest)
        if(EXISTS "${automationlab_root}/simulation" AND EXISTS "${automationlab_root}/docs")
            add_test(NAME station_workspace_paths COMMAND HistoryTest --workspace "${automationlab_root}")
            set_tests_properties(station_workspace_paths PROPERTIES TIMEOUT 20)
        endif()
        set_tests_properties(station_history PROPERTIES TIMEOUT 60)
        if(NOT WIN32)
            set_tests_properties(station_history PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        endif()
        add_executable(StationControllerTest tests/StationControllerTest.cpp)
        add_executable(CameraLineTest tests/CameraLineTest.cpp)
        target_link_libraries(CameraLineTest PRIVATE StationApplication Qt6::Sql)
        add_dependencies(CameraLineTest VisionStation)
        target_link_libraries(StationControllerTest PRIVATE StationApplication Qt6::SerialBus Qt6::Sql)
        add_dependencies(StationControllerTest VisionStation)
        copy_test_runtime(StationControllerTest)
        copy_sqlite_runtime(StationControllerTest)
        add_test(NAME station_controller COMMAND StationControllerTest)
        set_tests_properties(station_controller PROPERTIES TIMEOUT 60)
        if(EXISTS "${samples}/tray_004.png" AND EXISTS "${samples}/tray_001.png")
            add_executable(StationDatabaseTest tests/StationDatabaseTest.cpp)
            target_link_libraries(StationDatabaseTest PRIVATE StationApplication StationHistory Qt6::Sql Qt6::Network)
            add_dependencies(StationDatabaseTest VisionStation)
            copy_test_runtime(StationDatabaseTest)
            copy_sqlite_runtime(StationDatabaseTest)
            add_test(NAME station_sqlite_reopen COMMAND StationDatabaseTest "${samples}")
            set_tests_properties(station_sqlite_reopen PROPERTIES TIMEOUT 90)
        endif()
    endif()
    set(electronics_samples "${CMAKE_CURRENT_SOURCE_DIR}/tests/samples/electronics")
    if(BUILD_UI AND EXISTS "${electronics_samples}/lqfp48/tray_006/slot_12.png" AND EXISTS "${samples}/tray_001.png")
        add_executable(ManagementTest tests/ManagementTest.cpp)
        target_link_libraries(ManagementTest PRIVATE StationTools StationApplication)
        add_dependencies(ManagementTest VisionStation)
        add_test(NAME station_management COMMAND ManagementTest "${electronics_samples}/lqfp48" "${samples}/tray_001.png")
        set_tests_properties(station_management PROPERTIES TIMEOUT 140 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
        if(NOT WIN32)
            set_property(TEST station_management APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        endif()
    endif()
    if(EXISTS "${electronics_samples}/pico/tray_001/slot_01.png")
        add_vision_executable(ElectronicBatchTest tests/ElectronicBatchTest.cpp)
        target_link_libraries(ElectronicBatchTest PRIVATE BatchManager)
        add_test(NAME complete_tray_handoff COMMAND ElectronicBatchTest
            "${electronics_samples}" "${CMAKE_CURRENT_BINARY_DIR}/batch-tests/handoff")
        if(BUILD_UI)
            add_test(NAME station_sorting COMMAND StationControllerTest "${electronics_samples}/pico/tray_001")
            add_executable(RecoveryTest tests/RecoveryTest.cpp)
            target_link_libraries(RecoveryTest PRIVATE StationApplication StationLink Qt6::Sql)
            add_dependencies(RecoveryTest VisionStation)
            copy_test_runtime(RecoveryTest)
            copy_sqlite_runtime(RecoveryTest)
            add_test(NAME station_recovery COMMAND RecoveryTest "${electronics_samples}/pico/tray_001")
            set_tests_properties(station_recovery PROPERTIES TIMEOUT 150)
            set_tests_properties(station_sorting PROPERTIES TIMEOUT 90)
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
        # 下发仿真动作，只在指定独立测试工位时显式构建运行。
        add_executable(ManualDialogTest EXCLUDE_FROM_ALL tests/ManualDialogTest.cpp)
        target_link_libraries(ManualDialogTest PRIVATE ManualDialog StationDatabase)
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
