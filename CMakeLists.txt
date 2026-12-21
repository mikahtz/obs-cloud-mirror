cmake_minimum_required(VERSION 3.28...3.30)

project(obs-cloud-mirror VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

option(BUILD_UNIT_TESTS "Build standalone core unit tests without OBS SDK" OFF)
option(USE_LOCAL_OBS_DEPS "Use downloaded .deps SDK layout (obs-src/deps/qt6/obs-lib)" OFF)

set(CLOUD_MIRROR_DROPBOX_CLIENT_ID "" CACHE STRING "Optional built-in Dropbox OAuth Client ID (App Key)")
set(CLOUD_MIRROR_DROPBOX_CLIENT_SECRET "" CACHE STRING "Optional built-in Dropbox OAuth Client Secret (prefer PKCE)")
set(CLOUD_MIRROR_GDRIVE_CLIENT_ID "" CACHE STRING "Optional built-in Google Drive OAuth Client ID")
set(CLOUD_MIRROR_GDRIVE_CLIENT_SECRET "" CACHE STRING "Optional built-in Google Drive OAuth Client Secret (prefer OAuth proxy)")
set(CLOUD_MIRROR_OAUTH_PROXY_URL "" CACHE STRING "Optional HTTPS token-exchange proxy URL (keeps client_secret off clients)")

# ==============================================================================
# Standalone Unit Tests (no OBS Studio SDK or Qt6 required)
# ==============================================================================
if(BUILD_UNIT_TESTS)
  enable_testing()
  add_executable(obs_cloud_mirror_tests
    tests/test_chunk_buffer.cpp
    src/core/chunk-buffer.cpp
    src/core/helpers.cpp
  )
  target_include_directories(obs_cloud_mirror_tests PRIVATE src)
  add_test(NAME ChunkBufferTests COMMAND obs_cloud_mirror_tests)
  return()
endif()

# ==============================================================================
# OBS Studio Plugin Target
# ==============================================================================
if(USE_LOCAL_OBS_DEPS)
  set(LOCAL_DEPS_ROOT "${CMAKE_SOURCE_DIR}/.deps")
  set(OBS_SRC_DIR "${LOCAL_DEPS_ROOT}/obs-src/obs-studio-33.0.3-sources")
  set(Qt6_DIR "${LOCAL_DEPS_ROOT}/qt6/lib/cmake/Qt6")
  find_package(Qt6 COMPONENTS Widgets Core Gui REQUIRED)

  set(OBS_PLUGIN_INCLUDE_DIRS
    "${LOCAL_DEPS_ROOT}/obs-inc"
    "${OBS_SRC_DIR}/libobs"
    "${OBS_SRC_DIR}/frontend/api"
    "${LOCAL_DEPS_ROOT}/deps/include"
  )
  set(OBS_PLUGIN_LINK_LIBS
    "${LOCAL_DEPS_ROOT}/obs-lib/obs.lib"
    "${LOCAL_DEPS_ROOT}/obs-lib/obs-frontend-api.lib"
    "${LOCAL_DEPS_ROOT}/deps/lib/avformat.lib"
    "${LOCAL_DEPS_ROOT}/deps/lib/avcodec.lib"
    "${LOCAL_DEPS_ROOT}/deps/lib/avutil.lib"
    Qt6::Widgets
    Qt6::Core
    Qt6::Gui
  )
else()
  find_package(libobs REQUIRED)
  find_package(obs-frontend-api REQUIRED)
  find_package(Qt6 COMPONENTS Widgets Core Gui REQUIRED)
  find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil)

  set(OBS_PLUGIN_INCLUDE_DIRS ${FFMPEG_INCLUDE_DIRS})
  set(OBS_PLUGIN_LINK_LIBS
    OBS::libobs
    OBS::obs-frontend-api
    Qt6::Widgets
    Qt6::Core
    Qt6::Gui
    ${FFMPEG_LIBRARIES}
  )
endif()

if(NOT WIN32)
  find_package(CURL REQUIRED)
  find_package(OpenSSL REQUIRED)
endif()

add_library(${PROJECT_NAME} MODULE)

target_sources(${PROJECT_NAME} PRIVATE
  src/plugin-main.cpp
  src/core/chunk-buffer.cpp
  src/core/config-manager.cpp
  src/core/helpers.cpp
  src/core/stream-interceptor.cpp
  src/core/signal-router.cpp
  src/core/stream-muxer.cpp
  src/core/upload-pipeline.cpp
  src/cloud/http-client.cpp
  src/cloud/oauth-manager.cpp
  src/cloud/dropbox-provider.cpp
  src/cloud/gdrive-provider.cpp
  src/ui/cloud-mirror-dialog.cpp
  src/ui/cloud-mirror-dock.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
  src
  ${OBS_PLUGIN_INCLUDE_DIRS}
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  ${OBS_PLUGIN_LINK_LIBS}
)

if(WIN32)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    winhttp
    crypt32
    ws2_32
    shell32
    bcrypt
  )
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
  )
else()
  target_link_libraries(${PROJECT_NAME} PRIVATE
    CURL::libcurl
    OpenSSL::Crypto
  )
endif()

target_compile_definitions(${PROJECT_NAME} PRIVATE
  PLUGIN_VERSION="${PROJECT_VERSION}"
)

if(CLOUD_MIRROR_DROPBOX_CLIENT_ID)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    CLOUD_MIRROR_DROPBOX_CLIENT_ID="${CLOUD_MIRROR_DROPBOX_CLIENT_ID}"
  )
endif()
if(CLOUD_MIRROR_DROPBOX_CLIENT_SECRET)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    CLOUD_MIRROR_DROPBOX_CLIENT_SECRET="${CLOUD_MIRROR_DROPBOX_CLIENT_SECRET}"
  )
endif()
if(CLOUD_MIRROR_GDRIVE_CLIENT_ID)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    CLOUD_MIRROR_GDRIVE_CLIENT_ID="${CLOUD_MIRROR_GDRIVE_CLIENT_ID}"
  )
endif()
if(CLOUD_MIRROR_GDRIVE_CLIENT_SECRET)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    CLOUD_MIRROR_GDRIVE_CLIENT_SECRET="${CLOUD_MIRROR_GDRIVE_CLIENT_SECRET}"
  )
endif()
if(CLOUD_MIRROR_OAUTH_PROXY_URL)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    CLOUD_MIRROR_OAUTH_PROXY_URL="${CLOUD_MIRROR_OAUTH_PROXY_URL}"
  )
endif()

# Install plugin binary and locale files in OBS standard layout
set_target_properties(${PROJECT_NAME} PROPERTIES
  PREFIX ""
  OUTPUT_NAME "obs-cloud-mirror"
)

if(WIN32)
  install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION "obs-plugins/64bit"
    LIBRARY DESTINATION "obs-plugins/64bit"
  )
  install(DIRECTORY data/
    DESTINATION "data/obs-plugins/${PROJECT_NAME}"
  )
else()
  install(TARGETS ${PROJECT_NAME}
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/obs-plugins"
  )
  install(DIRECTORY data/
    DESTINATION "${CMAKE_INSTALL_DATADIR}/obs/obs-plugins/${PROJECT_NAME}"
  )
endif()
