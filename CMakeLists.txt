cmake_minimum_required(VERSION 3.13)
project(ec20 VERSION 0.1.0 LANGUAGES C)

option(EC20_BUILD_TESTS    "Build host unit tests"           ${PROJECT_IS_TOP_LEVEL})
option(EC20_BUILD_POSIX    "Build the POSIX (Linux/macOS) port and example" OFF)

add_library(ec20 STATIC
    src/ec20.c
    src/ec20_modem.c
    src/ec20_sock.c
    src/ec20_http.c
    src/ec20_mqtt.c
    src/ec20_sms.c
    src/ec20_gnss.c
    src/ec20_file.c
)
add_library(dst::ec20 ALIAS ec20)
target_include_directories(ec20 PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(ec20 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(ec20 PUBLIC c_std_99)

if(EC20_BUILD_POSIX)
    add_library(ec20_port_posix STATIC ports/posix/ec20_port_posix.c)
    target_include_directories(ec20_port_posix PUBLIC ports/posix)
    target_link_libraries(ec20_port_posix PUBLIC ec20)
    add_executable(posix_mqtt examples/posix_mqtt/main.c)
    target_link_libraries(posix_mqtt PRIVATE ec20_port_posix)
endif()

if(EC20_BUILD_TESTS)
    enable_testing()
    add_executable(test_ec20 tests/test_ec20.c)
    target_link_libraries(test_ec20 PRIVATE ec20)
    add_test(NAME ec20 COMMAND test_ec20)
endif()
