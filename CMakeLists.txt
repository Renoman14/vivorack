cmake_minimum_required(VERSION 3.22)
if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0)
endif()
project(VivoRack VERSION 0.5.0 LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()
set(CMAKE_CXX_STANDARD 17)
set(JUCE_DIR "${CMAKE_SOURCE_DIR}/../ext/juce7" CACHE PATH "JUCE 7.0.12 with juce.patch")
set(ASIO_DIR "${CMAKE_SOURCE_DIR}/../ext/asio" CACHE PATH "Steinberg ASIO SDK")
option(BUILD_TESTS "Test plugin" OFF)
add_subdirectory(${JUCE_DIR} juce)
juce_add_gui_app(VivoRack PRODUCT_NAME "VivoRack" COMPANY_NAME "VivoRack" VERSION 0.5.0
  BUNDLE_ID "com.vivorack.app" PLUGINHOST_AU TRUE
  MICROPHONE_PERMISSION_ENABLED TRUE MICROPHONE_PERMISSION_TEXT "VivoRack necesita las entradas de tu interfaz de audio."
  PLIST_TO_MERGE "<plist><dict><key>NSAppSleepDisabled</key><true/></dict></plist>")
target_sources(VivoRack PRIVATE Source/Main.cpp Source/Guard.c Source/GuardPosix.cpp)
target_compile_definitions(VivoRack PRIVATE
  JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1
  JUCE_ASIO=$<BOOL:${WIN32}> JUCE_WASAPI=0 JUCE_DIRECTSOUND=0
  JUCE_MODAL_LOOPS_PERMITTED=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0
  JUCE_APPLICATION_NAME_STRING="VivoRack" JUCE_APPLICATION_VERSION_STRING="0.5.0")
option(VR_FAKE_DEVICE "Simulated interface, only for tests" OFF)
if(VR_FAKE_DEVICE)
  target_compile_definitions(VivoRack PRIVATE VR_FAKE_DEVICE=1)
endif()
if(WIN32)
  target_include_directories(VivoRack PRIVATE ${ASIO_DIR}/common)
endif()
if(MINGW)
  target_link_options(VivoRack PRIVATE -static -static-libgcc -static-libstdc++ -s)
endif()
target_link_libraries(VivoRack PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_audio_devices)
if(BUILD_TESTS)
  add_subdirectory(tests)
endif()
