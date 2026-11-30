cmake_minimum_required(VERSION 3.16)
project(kinatric_httpd LANGUAGES CXX)
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$")
  message(FATAL_ERROR "Build for Linux or use Windows x64 with MSVC for local debugging.")
endif()
set(kinatric_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/kinatric_sdk/cmake")
find_package(kinatric CONFIG REQUIRED
  PATHS "${kinatric_DIR}"
  NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
find_package(OpenSSL 3 REQUIRED)
find_package(Threads REQUIRED)
add_executable(kinatric_httpd src/main.cpp src/api.cpp src/board.cpp)
target_compile_features(kinatric_httpd PRIVATE cxx_std_17)
target_include_directories(kinatric_httpd PRIVATE include)
target_include_directories(kinatric_httpd SYSTEM PRIVATE thirdparty/cpp-httplib thirdparty/nlohmann-json)
target_compile_definitions(kinatric_httpd PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(kinatric_httpd PRIVATE kinatric::sdk OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
set(runtime_library_dir lib)
if(WIN32)
  target_compile_definitions(kinatric_httpd PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
  target_compile_options(kinatric_httpd PRIVATE /bigobj /utf-8)
  kinatric_copy_runtime(kinatric_httpd)
  find_file(KINATRIC_SSL_DLL NAMES libssl-3-x64.dll libssl-3.dll
    HINTS "${OPENSSL_ROOT_DIR}" "${OPENSSL_ROOT_DIR}/bin" "${OPENSSL_INCLUDE_DIR}/../bin")
  find_file(KINATRIC_CRYPTO_DLL NAMES libcrypto-3-x64.dll libcrypto-3.dll
    HINTS "${OPENSSL_ROOT_DIR}" "${OPENSSL_ROOT_DIR}/bin" "${OPENSSL_INCLUDE_DIR}/../bin")
  if(NOT KINATRIC_SSL_DLL OR NOT KINATRIC_CRYPTO_DLL)
    message(FATAL_ERROR "Point OPENSSL_ROOT_DIR to an OpenSSL 3 x64 installation with runtime DLLs.")
  endif()
  add_custom_command(TARGET kinatric_httpd POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${KINATRIC_SSL_DLL}" "${KINATRIC_CRYPTO_DLL}" "$<TARGET_FILE_DIR:kinatric_httpd>")
  set(runtime_library_dir bin)
  install(FILES "${KINATRIC_SSL_DLL}" "${KINATRIC_CRYPTO_DLL}" DESTINATION bin)
else()
  set_target_properties(kinatric_httpd PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
  install(FILES deploy/install.sh deploy/kinatric_httpd.service DESTINATION deploy)
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/target-arch" "${CMAKE_SYSTEM_PROCESSOR}\n")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/target-arch" DESTINATION deploy)
endif()
install(TARGETS kinatric_httpd RUNTIME DESTINATION bin)
install(FILES "$<TARGET_FILE:kinatric::ddsc>" "$<TARGET_FILE:kinatric::ddscxx>" DESTINATION "${runtime_library_dir}")
install(DIRECTORY web/ DESTINATION web)
install(FILES config/kinatric_httpd.example.json DESTINATION config)
install(FILES README.md LICENSE LICENSING.md THIRD_PARTY_NOTICES.md DESTINATION .)
install(DIRECTORY LICENSES/ DESTINATION LICENSES)
install(FILES
  "${KINATRIC_PACKAGE_ROOT}/LICENSING.md"
  "${KINATRIC_PACKAGE_ROOT}/THIRD_PARTY_NOTICES.md"
  DESTINATION licenses/kinatric-sdk)
install(FILES "${KINATRIC_PACKAGE_ROOT}/LICENSE" DESTINATION licenses/kinatric-sdk)
install(DIRECTORY "${KINATRIC_PACKAGE_ROOT}/LICENSES/" DESTINATION licenses/kinatric-sdk/LICENSES)
install(FILES "${KINATRIC_PACKAGE_ROOT}/LICENSE" DESTINATION licenses RENAME Kinatric-SDK-LICENSE)
set(sdk_licenses "${KINATRIC_PACKAGE_ROOT}/thirdparty/licenses")
install(FILES
  "${sdk_licenses}/CycloneDDS-LICENSE.txt"
  "${sdk_licenses}/CycloneDDS-NOTICE.md"
  "${sdk_licenses}/CycloneDDS-CXX-LICENSE.txt"
  "${sdk_licenses}/protocol-definitions-BSD-3-Clause.txt"
  DESTINATION licenses)
install(FILES thirdparty/nlohmann-json/LICENSE DESTINATION licenses RENAME nlohmann-json-LICENSE)
install(FILES thirdparty/cpp-httplib/LICENSE DESTINATION licenses RENAME cpp-httplib-LICENSE)
