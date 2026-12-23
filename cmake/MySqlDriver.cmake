# Qt Windows 安装包一般只提供 SQLite 插件。用同版本 Qt 源码和官方客户端构建 QMYSQL。
set(MYSQL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mysql/mysql-8.4.13.1-winx64" CACHE PATH "MySQL Community Server ZIP directory")
get_filename_component(qt_version_dir "${Qt6_DIR}/../../../.." ABSOLUTE)
set(QT_MYSQL_SOURCE "${qt_version_dir}/Src/qtbase/src/plugins/sqldrivers/mysql" CACHE PATH "Qt mysql plugin sources matching Qt6")
if(WIN32)
    if(NOT EXISTS "${MYSQL_ROOT}/lib/libmysql.lib" OR NOT EXISTS "${MYSQL_ROOT}/include/mysql.h")
        message(FATAL_ERROR "MySQL SDK missing. Run tools/Setup-MySql.ps1 or set MYSQL_ROOT to the extracted Windows ZIP.")
    endif()
    if(NOT EXISTS "${QT_MYSQL_SOURCE}/qsql_mysql.cpp")
        message(FATAL_ERROR "Set QT_MYSQL_SOURCE to qtbase/src/plugins/sqldrivers/mysql from your Qt version.")
    endif()
    add_library(StationMySqlDriver MODULE
        "${QT_MYSQL_SOURCE}/main.cpp"
        "${QT_MYSQL_SOURCE}/qsql_mysql.cpp"
        "${QT_MYSQL_SOURCE}/qsql_mysql_p.h")
    target_compile_definitions(StationMySqlDriver PRIVATE QT_PLUGIN)
    target_include_directories(StationMySqlDriver PRIVATE "${MYSQL_ROOT}/include")
    target_link_libraries(StationMySqlDriver PRIVATE Qt6::SqlPrivate Qt6::CorePrivate "${MYSQL_ROOT}/lib/libmysql.lib")
    set_target_properties(StationMySqlDriver PROPERTIES AUTOMOC ON OUTPUT_NAME qsqlmysql DEBUG_POSTFIX d
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sqldrivers")
    file(GLOB mysql_crypto "${MYSQL_ROOT}/bin/libcrypto-*.dll" "${MYSQL_ROOT}/bin/libssl-*.dll")
    add_custom_command(TARGET StationMySqlDriver POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MYSQL_ROOT}/lib/libmysql.dll" ${mysql_crypto}
                "${CMAKE_CURRENT_BINARY_DIR}" COMMAND_EXPAND_LISTS VERBATIM)
endif()
