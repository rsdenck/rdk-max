cmake_minimum_required(VERSION 3.16)
project(matrix VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Quick Qml Gui Core Concurrent)
find_package(Qt6 QUIET COMPONENTS QuickControls2)

# Build Rust core staticlib
set(MATRIX_CORE_LIB ${CMAKE_CURRENT_SOURCE_DIR}/core/target/release/libmatrix_core.a)
add_custom_command(
  OUTPUT ${MATRIX_CORE_LIB}
  COMMAND cargo build --release --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/core/Cargo.toml
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/core
  DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/core/Cargo.toml
    ${CMAKE_CURRENT_SOURCE_DIR}/core/src/lib.rs
  COMMENT "Building matrix_core (Rust)"
  VERBATIM
)
add_custom_target(matrix_core_build DEPENDS ${MATRIX_CORE_LIB})

add_executable(matrix src/main.cpp)
add_dependencies(matrix matrix_core_build)
target_include_directories(matrix PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(matrix PRIVATE
  Qt6::Quick Qt6::Qml Qt6::Gui Qt6::Core Qt6::Concurrent
  ${MATRIX_CORE_LIB}
  dl pthread m ssl crypto
)

set_target_properties(matrix PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)

install(TARGETS matrix RUNTIME DESTINATION bin)
install(DIRECTORY qml/ DESTINATION share/matrix/qml)
install(DIRECTORY voice/ DESTINATION share/matrix/voice)
install(DIRECTORY assets/ DESTINATION share/matrix/assets)
install(FILES packaging/matrix.desktop DESTINATION share/applications)
install(FILES assets/matrix-icon.png DESTINATION share/icons/hicolor/256x256/apps RENAME matrix.png)
install(FILES packaging/matrix.service DESTINATION lib/systemd/user)
install(FILES packaging/matrix-logrotate DESTINATION /etc/logrotate.d RENAME matrix)

# CPack
set(CPACK_PACKAGE_NAME "matrix")
set(CPACK_PACKAGE_VENDOR "RDK")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Matrix - AI voice assistant for Linux (RDKOS/Aurora style)")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_CONTACT "RDK <rdk@localhost>")
set(CPACK_PACKAGE_MAINTAINER "RDK")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_EXECUTABLES "matrix;Matrix")
set(CPACK_GENERATOR "DEB;RPM")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6gui6, libqt6qml6, libqt6quick6, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-window, qml6-module-qtquick-templates, qml6-module-qtqml-workerscript, espeak-ng, python3, pulseaudio-utils, xdotool, wmctrl, x11-utils")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase, qt6-qtdeclarative, espeak-ng, python3, pulseaudio-utils")
include(CPack)
