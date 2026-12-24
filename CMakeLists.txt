cmake_minimum_required(VERSION 3.20)
project(DKMaterial VERSION 1.3.4 LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "DKMaterial currently targets Windows only")
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_dkmaterial_top_level ON)
else()
  set(_dkmaterial_top_level OFF)
endif()

option(DKMATERIAL_BUILD_STATIC "Build static library DKMaterial (DK::Material)" ON)
option(DKMATERIAL_BUILD_SHARED "Build shared C ABI library DKMaterial.dll (DK::MaterialShared)" ${_dkmaterial_top_level})
option(DKMATERIAL_BUILD_TESTS "Build and register DKMaterial CTest suite" ${_dkmaterial_top_level})
option(DKMATERIAL_BUILD_EXAMPLES "Build DKMaterial example executables" ${_dkmaterial_top_level})
option(DKMATERIAL_INSTALL "Generate CMake install and package targets" ${_dkmaterial_top_level})

set(DKMATERIAL_SOURCES
  src/EffectInterop.cpp
  src/GeometryClip.cpp
  src/ShadowEffect.cpp
  src/BackdropHost.cpp
  src/CompanionDriver.cpp
  src/GlassEdge.cpp
  src/NoiseSurface.cpp
  src/SolidFill.cpp
  src/CompositionGlass.cpp
  src/OpticalGlass.cpp
  src/SystemBackdrop.cpp
  src/MaterialPolicy.cpp
  src/MaterialEngine.cpp
  src/Diagnostics.cpp
  adapters/Win32Host.cpp
  adapters/CAbiBridge.cpp
)

set(DKMATERIAL_SYSTEM_LIBS
  user32
  gdi32
  dwmapi
  d2d1
  comctl32
  advapi32
  windowsapp
  CoreMessaging
  dxguid
)

function(_dkmaterial_configure_common target_name)
  target_compile_features(${target_name} PUBLIC cxx_std_20)
  set_target_properties(${target_name} PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_include_directories(${target_name}
    PUBLIC
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/DKMaterial>
      $<INSTALL_INTERFACE:include>
      $<INSTALL_INTERFACE:include/DKMaterial>
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_compile_definitions(${target_name}
    PRIVATE
      UNICODE
      _UNICODE
      NOMINMAX
      WIN32_LEAN_AND_MEAN
      _WIN32_WINNT=0x0A00
  )
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /utf-8 /bigobj /W3)
    # Every file includes the large C++/WinRT headers. `cmake --build --parallel` only runs
    # projects side by side, so the files of one target need /MP to compile in parallel.
    target_compile_options(${target_name} PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/MP>)
  endif()
endfunction()

if(DKMATERIAL_BUILD_STATIC)
  add_library(DKMaterial STATIC ${DKMATERIAL_SOURCES})
  add_library(DK::Material ALIAS DKMaterial)
  _dkmaterial_configure_common(DKMaterial)
  target_link_libraries(DKMaterial PUBLIC ${DKMATERIAL_SYSTEM_LIBS})
endif()

if(DKMATERIAL_BUILD_SHARED)
  add_library(DKMaterialShared SHARED ${DKMATERIAL_SOURCES} adapters/DKMaterial.def)
  add_library(DK::MaterialShared ALIAS DKMaterialShared)
  _dkmaterial_configure_common(DKMaterialShared)
  set_target_properties(DKMaterialShared PROPERTIES
    OUTPUT_NAME "DKMaterial"
    ARCHIVE_OUTPUT_NAME "DKMaterialShared"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
  target_compile_definitions(DKMaterialShared
    PRIVATE DKMATERIAL_EXPORTS
    INTERFACE DKMATERIAL_SHARED
  )
  target_link_libraries(DKMaterialShared PRIVATE ${DKMATERIAL_SYSTEM_LIBS})
endif()

if(DKMATERIAL_BUILD_EXAMPLES)
  if(DKMATERIAL_BUILD_STATIC)
    add_executable(dk_material_win32_demo WIN32 examples/win32_demo/main.cpp)
    target_link_libraries(dk_material_win32_demo PRIVATE DKMaterial d2d1 d3d11 dxgi dcomp dwrite)
    target_compile_definitions(dk_material_win32_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    if(MSVC)
      target_compile_options(dk_material_win32_demo PRIVATE /utf-8 /W3)
    endif()
  endif()

  if(DKMATERIAL_BUILD_SHARED)
    add_executable(dk_material_c_consumer examples/c_consumer/main.c)
    set_target_properties(dk_material_c_consumer PROPERTIES
      C_STANDARD 11
      C_STANDARD_REQUIRED ON
      C_EXTENSIONS OFF
    )
    target_link_libraries(dk_material_c_consumer PRIVATE DKMaterialShared)
    if(MSVC)
      # The consumer doubles as a test and calls the ABI inside assert(); keep the
      # asserts in Release builds (as dk_material_test does) or it checks nothing.
      target_compile_options(dk_material_c_consumer PRIVATE /utf-8 /W3 /UNDEBUG)
    endif()
  endif()
endif()

if(DKMATERIAL_BUILD_TESTS)
  include(CTest)
  if(BUILD_TESTING)
    if(DKMATERIAL_BUILD_STATIC)
      add_executable(dk_material_test tests/MaterialEngineTest.cpp)
      target_link_libraries(dk_material_test PRIVATE DKMaterial)
      target_compile_definitions(dk_material_test PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
      if(MSVC)
        target_compile_options(dk_material_test PRIVATE /utf-8 /UNDEBUG)
      endif()
      add_test(NAME dk_material_engine COMMAND dk_material_test)
      # 1000 show/hide cycles, 100 material switches and 50 theme switches with GDI/USER
      # handle leak checks; previously only run by hand.
      add_test(NAME dk_material_engine_stress COMMAND dk_material_test --stress)
    endif()

    if(DKMATERIAL_BUILD_SHARED)
      if(NOT TARGET dk_material_c_consumer)
        add_executable(dk_material_c_consumer examples/c_consumer/main.c)
        set_target_properties(dk_material_c_consumer PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_link_libraries(dk_material_c_consumer PRIVATE DKMaterialShared)
        if(MSVC)
          target_compile_options(dk_material_c_consumer PRIVATE /utf-8 /W3 /UNDEBUG)
        endif()
      endif()
      add_test(NAME dk_material_c_consumer COMMAND dk_material_c_consumer)

      find_package(Python3 COMPONENTS Interpreter QUIET)
      if(Python3_FOUND)
        add_test(
          NAME dk_material_python_binding
          COMMAND "${CMAKE_COMMAND}" -E env "DKMATERIAL_DLL=$<TARGET_FILE:DKMaterialShared>"
                  "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/bindings/python/tests/test_dkmaterial.py"
        )
      endif()
    endif()
  endif()
endif()

if(DKMATERIAL_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)

  set(_install_targets)
  if(DKMATERIAL_BUILD_STATIC)
    list(APPEND _install_targets DKMaterial)
  endif()
  if(DKMATERIAL_BUILD_SHARED)
    list(APPEND _install_targets DKMaterialShared)
  endif()

  if(_install_targets)
    install(TARGETS ${_install_targets}
      EXPORT DKMaterialTargets
      RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
      LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
      INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )

    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
      DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )

    configure_package_config_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DKMaterialConfig.cmake.in"
      "${CMAKE_CURRENT_BINARY_DIR}/DKMaterialConfig.cmake"
      INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/DKMaterial"
    )

    write_basic_package_version_file(
      "${CMAKE_CURRENT_BINARY_DIR}/DKMaterialConfigVersion.cmake"
      VERSION ${PROJECT_VERSION}
      COMPATIBILITY SameMajorVersion
    )

    install(EXPORT DKMaterialTargets
      FILE DKMaterialTargets.cmake
      NAMESPACE DK::
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/DKMaterial"
    )

    install(FILES
      "${CMAKE_CURRENT_BINARY_DIR}/DKMaterialConfig.cmake"
      "${CMAKE_CURRENT_BINARY_DIR}/DKMaterialConfigVersion.cmake"
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/DKMaterial"
    )
  endif()
endif()
