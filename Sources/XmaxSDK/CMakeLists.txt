#
#  CMakeLists.txt
#  XmaxSDK
#
#  Author: 翁跃庭 (Yueting Weng)
#  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
#
#  Copyright (c) 2026 XMAX.AI PTE. LTD.
#

find_package(Threads REQUIRED)
set(XMAX_SRC "${CMAKE_CURRENT_SOURCE_DIR}")
set(XMAX_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include("${XMAX_REPO_ROOT}/cmake/CheckLayers.cmake")

function(xmax_module name)
  add_library(${name} STATIC ${ARGN})
  target_include_directories(${name} PUBLIC "${XMAX_REPO_ROOT}/include" PRIVATE "${XMAX_SRC}" "${XMAX_JSON_INCLUDE_DIR}")
  set_target_properties(${name} PROPERTIES CXX_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
  if(WIN32)
    target_compile_definitions(${name} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  endif()
  if(MSVC)
    target_compile_options(${name} PRIVATE /W4 /utf-8 "$<$<CONFIG:Release>:/Z7>")
  else()
    target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

xmax_module(xmax_foundation
  Foundation/Media/Audio/AudioRenderer.cpp
  Foundation/Logging/XmaxLogger.cpp
  Foundation/RTC/RtcFactory.cpp
  Foundation/RTC/RtcStatsLogger.cpp
  Foundation/RTC/RtcVideoFrameSequence.cpp
  Foundation/Media/Audio/MicrophoneDevices.cpp
  Foundation/Media/QuickTimeEdit.cpp
  Foundation/Media/VideoFileReader.cpp
  Foundation/Media/VideoFrame.cpp
  Foundation/Media/FrameConverter.cpp
  Foundation/Media/UploadImage.cpp
  Foundation/Render/WindowRenderer.cpp
  Foundation/Crypto/Sha1.cpp
  Foundation/Storage/PreferenceStore.cpp
  Foundation/Runtime/RuntimeInfo.cpp
  Foundation/Network/NativeHttp.cpp)
target_link_libraries(xmax_foundation PUBLIC Threads::Threads)
target_compile_definitions(xmax_foundation PRIVATE XMAX_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_sources(xmax_foundation PRIVATE
    Foundation/Media/Camera/MediaFoundationCamera.cpp
    Foundation/Media/Camera/CameraPositions.cpp)
  if(MSVC)
    # The Windows SDK projection uses standard C++ coroutines on current MSVC.
    set_source_files_properties(Foundation/Media/Camera/CameraPositions.cpp
      PROPERTIES COMPILE_OPTIONS "/std:c++20")
    target_link_libraries(xmax_foundation PRIVATE runtimeobject)
  endif()
  target_compile_definitions(xmax_foundation PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(xmax_foundation PRIVATE windowscodecs oleaut32 winhttp bcrypt mf mfplat mfreadwrite mfuuid ole32 gdi32 msimg32 user32 shell32 uuid)
else()
  find_package(CURL REQUIRED)
  target_link_libraries(xmax_foundation PRIVATE CURL::libcurl)
  if(APPLE)
    enable_language(OBJCXX)
    set_target_properties(xmax_foundation PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED YES)
    target_sources(xmax_foundation PRIVATE Foundation/Media/Camera/AVFoundationCamera.mm)
    set_source_files_properties(Foundation/Media/Camera/AVFoundationCamera.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(xmax_foundation PRIVATE "-framework ImageIO" "-framework CoreGraphics" "-framework Foundation" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" objc)
  else()
    target_sources(xmax_foundation PRIVATE Foundation/Media/Camera/UnavailableCamera.cpp)
  endif()
endif()
if(XMAX_WITH_TRTC OR XMAX_WITH_VERTC OR BUILD_TESTING)
  target_sources(xmax_foundation PRIVATE Foundation/RTC/NativeRtcManager.cpp)
endif()
if(XMAX_WITH_TRTC OR BUILD_TESTING)
  target_sources(xmax_foundation PRIVATE Foundation/RTC/TRTC/TrtcVideoBuffer.cpp)
endif()
if(XMAX_WITH_TRTC)
  target_sources(xmax_foundation PRIVATE Foundation/RTC/TRTC/TrtcRtcManager.cpp)
  target_include_directories(xmax_foundation SYSTEM PRIVATE "${XMAX_TRTC_INCLUDE}" "${XMAX_TRTC_INCLUDE}/TRTC")
  target_link_libraries(xmax_foundation PRIVATE "${XMAX_TRTC_LIBRARY}")
  target_compile_definitions(xmax_foundation PRIVATE XMAX_WITH_TRTC=1)
endif()
if(XMAX_WITH_VERTC)
  target_sources(xmax_foundation PRIVATE Foundation/RTC/VeRTC/VeRtcManager.cpp)
  target_include_directories(xmax_foundation SYSTEM PRIVATE "${XMAX_VERTC_INCLUDE}")
  target_link_libraries(xmax_foundation PRIVATE "${XMAX_VERTC_LIBRARY}")
  target_compile_definitions(xmax_foundation PRIVATE XMAX_WITH_VERTC=1)
endif()
if(XMAX_WITH_AGORA)
  find_path(AGORA_INCLUDE_DIR IAgoraRtcEngine.h HINTS "${XMAX_AGORA_ROOT}/high_level_api/include" "${XMAX_AGORA_ROOT}/include" REQUIRED)
  find_library(AGORA_LIBRARY NAMES agora_rtc_sdk.dll agora_rtc_sdk AgoraRtcKit HINTS "${XMAX_AGORA_ROOT}/x86_64" "${XMAX_AGORA_ROOT}/lib" REQUIRED)
  target_sources(xmax_foundation PRIVATE Foundation/RTC/Agora/AgoraRtcManager.cpp)
  target_include_directories(xmax_foundation PRIVATE "${AGORA_INCLUDE_DIR}")
  target_link_libraries(xmax_foundation PRIVATE "${AGORA_LIBRARY}")
  target_compile_definitions(xmax_foundation PRIVATE XMAX_WITH_AGORA=1)
endif()

xmax_module(xmax_service
  Service/Media/MediaService.cpp
  Service/Network/Config.cpp
  Service/Network/ApiService.cpp
  Service/Realtime/RealtimeTiming.cpp
  Service/Realtime/RealtimeSessionService.cpp
  Service/Realtime/RealtimeSessionHeartbeat.cpp
  Service/Realtime/RealtimeEventRelayService.cpp
  Service/Storage/StorageService.cpp
)
target_link_libraries(xmax_service PUBLIC xmax_foundation)
if(APPLE)
  target_link_libraries(xmax_service PRIVATE "-framework CoreFoundation")
endif()
xmax_module(xmax_stream
  Stream/StreamController.cpp
  Stream/Encoding/EncodingBitratePolicy.cpp
  Stream/Quality/QualityController.cpp
  Stream/Room/RoomEvent.cpp
  Stream/Room/MessageCodec.cpp
  Stream/Room/RoomMessageSender.cpp
  Stream/Room/RoomHeartbeat.cpp
  Stream/Room/RoomMessageDecoder.cpp
  Stream/Room/RoomController.cpp
  Stream/Room/RoomCommandController.cpp
  Stream/Room/RoomCommandController.Scheduling.cpp
  Stream/Room/RoomCommandController.Transmission.cpp
)
target_link_libraries(xmax_stream PUBLIC xmax_service)
xmax_module(xmax_media
  Media/Audio/MicrophoneCaptureController.cpp
  Media/Audio/WasapiMicrophone.cpp
  Media/External/ExternalVideoController.cpp
  Media/Video/LocalVideoPlayer.cpp
  Media/Video/VideoFrameScaler.cpp
  Media/Video/VideoPlaneResampler.cpp
  Media/Camera/CameraController.cpp
)
target_link_libraries(xmax_media PUBLIC xmax_service)
xmax_module(xmax_render
  Render/Playback/PlaybackTimeline.cpp Render/Playback/RealtimeMediaPlayer.cpp
  Render/Video/RemoteVideoFramePipeline.cpp Render/Video/RemoteMediaFrameDispatcher.cpp
  Render/Video/ResultVideoColor.cpp
  Render/Beauty/RemoteVideoBeautyPipeline.cpp Render/Beauty/VideoBeautyProcessor.cpp)
target_link_libraries(xmax_render PUBLIC xmax_service)
if(WIN32 AND XMAX_WITH_AGORA)
  find_path(AGORA_LOW_LEVEL_INCLUDE_DIR IAgoraService.h
    HINTS "${XMAX_AGORA_LOW_LEVEL_INCLUDE_DIR}" "${XMAX_AGORA_ROOT}/low_level_api/include" "${AGORA_INCLUDE_DIR}" REQUIRED)
  add_executable(XmaxVideoBeautyWorker "${XMAX_REPO_ROOT}/Sources/VideoBeautyWorker/main.cpp")
  set_target_properties(XmaxVideoBeautyWorker PROPERTIES OUTPUT_NAME "Xmax.VideoBeautyWorker")
  target_include_directories(XmaxVideoBeautyWorker PRIVATE "${AGORA_LOW_LEVEL_INCLUDE_DIR}")
  target_link_libraries(XmaxVideoBeautyWorker PRIVATE "${AGORA_LIBRARY}")
  target_compile_definitions(xmax_render PRIVATE XMAX_WITH_AGORA=1)
  target_link_libraries(xmax_render PRIVATE advapi32 ole32)
  add_dependencies(xmax_render XmaxVideoBeautyWorker)
  install(TARGETS XmaxVideoBeautyWorker RUNTIME DESTINATION bin)
endif()
xmax_module(xmax_core
  Core/Realtime/XmaxRealtimeConnectionManager.cpp
  Core/Realtime/XmaxRealtimeLifecycleManager.cpp
  Core/Realtime/XmaxRealtimeFactory.cpp
  Core/Realtime/XmaxRealtimeManager.Camera.cpp
  Core/Realtime/XmaxRealtimeManager.VideoTrack.cpp
  Core/Realtime/XmaxRealtimeManager.Generation.cpp
  Core/Realtime/XmaxRealtimeManager.Microphone.cpp
  Core/Realtime/XmaxRealtimeManager.cpp
)
target_link_libraries(xmax_core PUBLIC xmax_service xmax_stream xmax_media xmax_render)

# Header files are part of each module so IDE search and navigation include public models.
foreach(layer IN ITEMS Foundation Service Stream Media Render Core)
  string(TOLOWER "${layer}" module)
  file(GLOB_RECURSE module_headers CONFIGURE_DEPENDS "${XMAX_SRC}/${layer}/*.hpp")
  target_sources(xmax_${module} PRIVATE ${module_headers})
  source_group(TREE "${XMAX_SRC}" FILES ${module_headers})
endforeach()

file(GLOB_RECURSE public_headers CONFIGURE_DEPENDS "${XMAX_REPO_ROOT}/include/xmax/*.h" "${XMAX_REPO_ROOT}/include/xmax/*.hpp")
add_library(XmaxSDK SHARED CAPI/xmax_c_api.cpp ${public_headers})
add_library(Xmax::SDK ALIAS XmaxSDK)
target_include_directories(XmaxSDK PUBLIC $<BUILD_INTERFACE:${XMAX_REPO_ROOT}/include> $<INSTALL_INTERFACE:include> PRIVATE "${XMAX_SRC}" "${XMAX_JSON_INCLUDE_DIR}")
target_link_libraries(XmaxSDK PRIVATE xmax_core)
if(MSVC AND (XMAX_WITH_TRTC OR XMAX_WITH_VERTC))
  target_link_libraries(XmaxSDK PRIVATE delayimp)
  if(XMAX_WITH_TRTC)
    target_link_options(XmaxSDK PRIVATE /DELAYLOAD:liteav.dll)
  endif()
  if(XMAX_WITH_VERTC)
    target_link_options(XmaxSDK PRIVATE /DELAYLOAD:VolcEngineRTC.dll)
  endif()
endif()
target_compile_definitions(XmaxSDK PRIVATE XMAX_BUILDING_SDK=1 XMAX_VERSION="${PROJECT_VERSION}")
set_target_properties(XmaxSDK PROPERTIES EXPORT_NAME SDK VERSION ${PROJECT_VERSION} SOVERSION 2 CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
if(APPLE)
  # Older libc++ headers can force default visibility on template instantiations.
  # Limit the shared-library boundary to the public C entry points on every toolchain.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${XMAX_REPO_ROOT}/include/xmax/xmax.h")
  file(READ "${XMAX_REPO_ROOT}/include/xmax/xmax.h" XMAX_PUBLIC_HEADER)
  string(REGEX MATCHALL "XMAX_CALL[ \t\r\n]+xmax_[A-Za-z0-9_]+[ \t\r\n]*\\(" XMAX_PUBLIC_FUNCTIONS "${XMAX_PUBLIC_HEADER}")
  set(XMAX_EXPORTED_SYMBOLS "")
  foreach(function IN LISTS XMAX_PUBLIC_FUNCTIONS)
    string(REGEX REPLACE "XMAX_CALL[ \t\r\n]+(xmax_[A-Za-z0-9_]+)[ \t\r\n]*\\(" "_\\1\n" symbol "${function}")
    string(APPEND XMAX_EXPORTED_SYMBOLS "${symbol}")
  endforeach()
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDK.exports" CONTENT "${XMAX_EXPORTED_SYMBOLS}")
  target_link_options(XmaxSDK PRIVATE "LINKER:-exported_symbols_list,${CMAKE_CURRENT_BINARY_DIR}/XmaxSDK.exports")
  set_property(TARGET XmaxSDK APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDK.exports")
endif()
if(WIN32)
  set_target_properties(XmaxSDK PROPERTIES PREFIX "")
  if(XMAX_WITH_AGORA)
    file(GLOB XMAX_AGORA_RUNTIME_DLLS CONFIGURE_DEPENDS "${XMAX_AGORA_ROOT}/x86_64/*.dll")
    if(NOT XMAX_AGORA_RUNTIME_DLLS)
      message(FATAL_ERROR "Agora runtime DLLs are missing from XMAX_AGORA_ROOT/x86_64")
    endif()
    add_custom_command(TARGET XmaxSDK POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XMAX_AGORA_RUNTIME_DLLS} $<TARGET_FILE_DIR:XmaxSDK>)
  endif()
endif()
if(MSVC)
  enable_language(RC)
  configure_file("${XMAX_REPO_ROOT}/cmake/XmaxSDKVersion.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKVersion.rc" @ONLY)
  target_sources(XmaxSDK PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKVersion.rc")
  target_compile_options(XmaxSDK PRIVATE /W4 /utf-8 "$<$<CONFIG:Release>:/Z7>")
  target_link_options(XmaxSDK PRIVATE "$<$<CONFIG:Release>:/DEBUG:FULL>" "$<$<CONFIG:Release>:/OPT:REF>" "$<$<CONFIG:Release>:/OPT:ICF>")
else()
  target_compile_options(XmaxSDK PRIVATE -Wall -Wextra -Wpedantic)
endif()
include(GNUInstallDirs)
if(XMAX_RTC_DLLS)
  add_custom_command(TARGET XmaxSDK POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XMAX_RTC_DLLS} $<TARGET_FILE_DIR:XmaxSDK>)
  install(FILES ${XMAX_RTC_DLLS} DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(TARGETS XmaxSDK EXPORT XmaxSDKTargets RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY "${XMAX_REPO_ROOT}/include/" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES "${XMAX_REPO_ROOT}/LICENSE" "${XMAX_REPO_ROOT}/THIRD_PARTY_NOTICES.txt" DESTINATION ${CMAKE_INSTALL_DATADIR}/XmaxSDK)
install(FILES "${XMAX_JSON_LICENSE_FILE}" DESTINATION licenses RENAME nlohmann-json-MIT.txt)
if(MSVC)
  install(FILES "$<TARGET_PDB_FILE:XmaxSDK>" DESTINATION symbols OPTIONAL)
endif()
if(WIN32 AND XMAX_WITH_AGORA)
  install(DIRECTORY "${XMAX_AGORA_ROOT}/x86_64/" DESTINATION ${CMAKE_INSTALL_BINDIR} FILES_MATCHING PATTERN "*.dll")
endif()
install(EXPORT XmaxSDKTargets NAMESPACE Xmax:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XmaxSDK)
include(CMakePackageConfigHelpers)
configure_package_config_file("${XMAX_REPO_ROOT}/cmake/XmaxSDKConfig.cmake.in" "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKConfig.cmake" INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XmaxSDK)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKConfigVersion.cmake" VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/XmaxSDKConfigVersion.cmake" DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/XmaxSDK)
if(BUILD_TESTING)
  # Opt-in measurements; never open cameras or assert host-dependent timings in CTest.
  add_executable(xmax_media_benchmark ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/media_benchmark.cpp)
  target_include_directories(xmax_media_benchmark PRIVATE "${XMAX_SRC}")
  target_link_libraries(xmax_media_benchmark PRIVATE xmax_media)
  if(WIN32)
    add_executable(xmax_windows_platform_tests ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/windows_platform_tests.cpp)
    target_compile_definitions(xmax_windows_platform_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_include_directories(xmax_windows_platform_tests PRIVATE "${XMAX_SRC}")
    target_link_libraries(xmax_windows_platform_tests PRIVATE XmaxSDK xmax_media user32)
    add_test(NAME windows_platform COMMAND xmax_windows_platform_tests)
    set_tests_properties(windows_platform PROPERTIES TIMEOUT 30)
  endif()
  add_test(NAME architecture COMMAND ${CMAKE_COMMAND} -DXMAX_SRC=${XMAX_SRC} -P ${XMAX_REPO_ROOT}/cmake/CheckLayers.cmake)
  add_executable(xmax_core_tests ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/core_tests.cpp)
  target_include_directories(xmax_core_tests PRIVATE "${XMAX_SRC}" "${XMAX_JSON_INCLUDE_DIR}")
  target_link_libraries(xmax_core_tests PRIVATE xmax_core)
  add_test(NAME core COMMAND xmax_core_tests)
  add_executable(xmax_layer_tests ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/layer_tests.cpp)
  target_include_directories(xmax_layer_tests PRIVATE "${XMAX_SRC}" "${XMAX_JSON_INCLUDE_DIR}")
  target_link_libraries(xmax_layer_tests PRIVATE xmax_service xmax_stream xmax_media xmax_render)
  add_test(NAME layers COMMAND xmax_layer_tests)
  foreach(suite IN ITEMS playback rtc_provider feature storage logging frame_conversion alignment realtime_extensions lifecycle camera_recovery camera_creation local_video video_beauty credit_balance signaling billing_heartbeat realtime_media_flow)
    add_executable(xmax_${suite}_tests ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/${suite}_tests.cpp)
    target_include_directories(xmax_${suite}_tests PRIVATE "${XMAX_SRC}" "${XMAX_JSON_INCLUDE_DIR}")
    target_link_libraries(xmax_${suite}_tests PRIVATE xmax_core)
    if(MSVC)
      target_compile_options(xmax_${suite}_tests PRIVATE /utf-8)
    endif()
    add_test(NAME ${suite} COMMAND xmax_${suite}_tests)
    set_tests_properties(${suite} PROPERTIES TIMEOUT 30)
  endforeach()
  target_link_libraries(xmax_alignment_tests PRIVATE XmaxSDK)
  # Compile the C boundary into the injected-backend fixture so its C++ RTTI and platform adapters have
  # one owner. Installed C and C++ consumers separately exercise the actual shared-library boundary.
  target_sources(xmax_storage_tests PRIVATE CAPI/xmax_c_api.cpp)
  target_compile_definitions(xmax_storage_tests PRIVATE XMAX_BUILDING_SDK=1 XMAX_VERSION="${PROJECT_VERSION}")
  target_sources(xmax_credit_balance_tests PRIVATE CAPI/xmax_c_api.cpp)
  target_compile_definitions(xmax_credit_balance_tests PRIVATE XMAX_BUILDING_SDK=1 XMAX_VERSION="${PROJECT_VERSION}")
  target_sources(xmax_realtime_extensions_tests PRIVATE CAPI/xmax_c_api.cpp)
  target_compile_definitions(xmax_realtime_extensions_tests PRIVATE XMAX_BUILDING_SDK=1 XMAX_VERSION="${PROJECT_VERSION}")
  target_sources(xmax_camera_creation_tests PRIVATE CAPI/xmax_c_api.cpp)
  target_compile_definitions(xmax_camera_creation_tests PRIVATE XMAX_BUILDING_SDK=1 XMAX_VERSION="${PROJECT_VERSION}")
  add_executable(xmax_c_consumer ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/c_consumer.c)
  target_link_libraries(xmax_c_consumer PRIVATE XmaxSDK)
  add_test(NAME c_abi COMMAND xmax_c_consumer)
  add_executable(xmax_cpp_consumer ${XMAX_REPO_ROOT}/Tests/XmaxSDKTests/cpp_consumer.cpp)
  target_link_libraries(xmax_cpp_consumer PRIVATE XmaxSDK)
  add_test(NAME cpp_wrapper COMMAND xmax_cpp_consumer)
  set_tests_properties(core layers c_abi cpp_wrapper PROPERTIES TIMEOUT 45)
endif()
