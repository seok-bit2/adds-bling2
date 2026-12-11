# Builds BlingEffect.plugin (macOS). Configure from the repo root with -DAE_SDK=... -DORT_ROOT=...
if(NOT APPLE)
  message(WARNING "plugin/: only the macOS build is set up so far; Windows (.aex) comes next.")
  return()
endif()

set(AE_HEADERS ${AE_SDK}/Examples/Headers)
add_library(BlingEffect MODULE BlingEffect.cpp)
target_include_directories(BlingEffect PRIVATE ${AE_HEADERS} ${AE_HEADERS}/SP ${AE_HEADERS}/adobesdk ${AE_SDK}/Examples/Util)
target_link_libraries(BlingEffect PRIVATE bling_core "-framework CoreFoundation")
if(BLING_USE_COREML)
  target_compile_definitions(bling_core PRIVATE BLING_USE_COREML=1)
endif()
set_target_properties(BlingEffect PROPERTIES
  BUNDLE TRUE
  BUNDLE_EXTENSION plugin
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in
  INSTALL_RPATH "@loader_path/../Frameworks"
  BUILD_WITH_INSTALL_RPATH TRUE)

# PiPL resource -> Contents/Resources/BlingEffect.rsrc
set(RSRC ${CMAKE_CURRENT_BINARY_DIR}/BlingEffect.rsrc)
add_custom_command(OUTPUT ${RSRC}
  COMMAND xcrun Rez -o ${RSRC} -useDF -d AE_OS_MAC -d __MACH__ -arch arm64 -arch x86_64
          -i ${AE_HEADERS} -i ${AE_HEADERS}/SP -i ${AE_HEADERS}/adobesdk -i ${AE_SDK}/Examples/Resources
          ${CMAKE_CURRENT_SOURCE_DIR}/BlingPiPL.r
  DEPENDS BlingPiPL.r)
add_custom_target(BlingPiPL DEPENDS ${RSRC})
add_dependencies(BlingEffect BlingPiPL)

# Copy the resource, the models and ONNX Runtime into the bundle
# only the versioned file (the plain .dylib is a symlink to it; the install name points at the versioned one)
file(GLOB ORT_DYLIBS ${ORT_ROOT}/lib/libonnxruntime.*.dylib)
add_custom_command(TARGET BlingEffect POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:BlingEffect>/Resources
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:BlingEffect>/Frameworks
  COMMAND ${CMAKE_COMMAND} -E copy ${RSRC} $<TARGET_BUNDLE_CONTENT_DIR:BlingEffect>/Resources/BlingEffect.rsrc
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/models/face_detector.onnx
          ${CMAKE_SOURCE_DIR}/models/face_landmarks_detector.onnx ${CMAKE_SOURCE_DIR}/models/selfie_multiclass.onnx
          $<TARGET_BUNDLE_CONTENT_DIR:BlingEffect>/Resources/
  COMMAND ${CMAKE_COMMAND} -E copy ${ORT_DYLIBS} $<TARGET_BUNDLE_CONTENT_DIR:BlingEffect>/Frameworks/
  # ad-hoc signature so Apple Silicon will load it; replaced by a Developer ID signature for release
  COMMAND codesign --force --deep -s - $<TARGET_BUNDLE_DIR:BlingEffect>)
