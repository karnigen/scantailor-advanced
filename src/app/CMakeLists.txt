set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

set(resource_files
    resources.qrc
    dark_scheme/dark_scheme.qrc
    light_scheme/light_scheme.qrc)
list_items_prepend(resource_files "${SCANTAILOR_RESOURCES_DIR}/")

set(gui_only_sources
    CompletionSound.cpp CompletionSound.h
    ExternalToolCheck.cpp ExternalToolCheck.h
    RelinkablePathVisualization.cpp RelinkablePathVisualization.h
    RelinkingModel.cpp RelinkingModel.h
    RelinkingSortingModel.cpp RelinkingSortingModel.h
    RelinkingListView.cpp RelinkingListView.h
    RelinkingDialog.cpp RelinkingDialog.h
    ConfigurationDialog.cpp ConfigurationDialog.h
    SettingsDialog.cpp SettingsDialog.h
    FixDpiDialog.cpp FixDpiDialog.h
    LoadFilesStatusDialog.cpp LoadFilesStatusDialog.h
    ProjectCreationContext.cpp ProjectCreationContext.h
    ProjectOpeningContext.cpp ProjectOpeningContext.h
    OutOfMemoryDialog.cpp OutOfMemoryDialog.h
    ThumbnailSequence.cpp ThumbnailSequence.h
    ProjectFilesDialog.cpp ProjectFilesDialog.h
    ProjectSettingsSnapshot.cpp ProjectSettingsSnapshot.h
    NewOpenProjectPanel.cpp NewOpenProjectPanel.h
    SystemLoadWidget.cpp SystemLoadWidget.h
    MainWindow.cpp MainWindow.h
    main.cpp
    StatusBarPanel.cpp StatusBarPanel.h
    DefaultParamsDialog.cpp DefaultParamsDialog.h)

set(gui_only_ui_files
    AboutDialog.ui
    BatchProcessingLowerPanel.ui
    DefaultParamsDialog.ui
    FixDpiDialog.ui
    LoadFilesStatusDialog.ui
    MainWindow.ui
    NewOpenProjectPanel.ui
    OutOfMemoryDialog.ui
    ProjectFilesDialog.ui
    RelinkingDialog.ui
    RemovePagesDialog.ui
    SettingsDialog.ui
    StatusBarPanel.ui
    SystemLoadWidget.ui)

set(win32_resource_file "")
if (WIN32)
  string(REPLACE "/" "\\\\" SCANTAILOR_WIN_DIR_NATIVE "${SCANTAILOR_RESOURCES_DIR}/win32")
  configure_file("${SCANTAILOR_RESOURCES_DIR}/win32/resources.rc.in" "${CMAKE_BINARY_DIR}/resources.rc" @ONLY)
  set(rc_file "${CMAKE_BINARY_DIR}/resources.rc")
  file(GLOB win32_resources "${SCANTAILOR_RESOURCES_DIR}/win32/*.ico")
  set_source_files_properties(
      "${rc_file}" PROPERTIES
      OBJECT_DEPENDS ${win32_resources})
  if (MINGW)
    # CMake doesn't know how to process .rc files with MinGW.
    set(win32_resource_file "${CMAKE_BINARY_DIR}/win32_resources.o")
    add_custom_command(
        OUTPUT "${win32_resource_file}"
        WORKING_DIRECTORY "${SCANTAILOR_RESOURCES_DIR}/win32"
        COMMAND windres -i "${rc_file}" -o "${win32_resource_file}"
        MAIN_DEPENDENCY "${rc_file}"
        DEPENDS ${win32_resources})
  else()
    set(win32_resource_file "${rc_file}")
  endif()
endif()

add_executable(
    ${target_name} WIN32 ${gui_only_sources} ${gui_only_ui_files}
    ${resource_files} ${win32_resource_file})
target_link_libraries(
    ${target_name}
    PRIVATE core ${EXTRA_LIBS})
target_include_directories(
    ${target_name}
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
    "$<TARGET_PROPERTY:TIFF::TIFF,INTERFACE_INCLUDE_DIRECTORIES>")
install(TARGETS ${target_name}
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    BUNDLE DESTINATION ".")

if (WIN32)
  #manage plugins with windeployqt.
  add_custom_command(
    TARGET ${target_name}
    POST_BUILD
    COMMAND ${QT_BINDIR}/windeployqt  $<TARGET_FILE:${target_name}>
    COMMENT "deploy qt files alongside binary (e.g. plugins)"
  )
  install(CODE "execute_process(COMMAND \"${QT_BINDIR}/windeployqt\" \"\$\{CMAKE_INSTALL_PREFIX\}\")")
endif()

if (APPLE AND CMAKE_MACOSX_BUNDLE)
  set(pdf_helpers_build_dir "$<TARGET_FILE_DIR:${target_name}>/../Resources/pdf-tools")
  set(chandra_helpers_build_dir "$<TARGET_FILE_DIR:${target_name}>/../Resources/chandra")
else()
  set(pdf_helpers_build_dir "$<TARGET_FILE_DIR:${target_name}>/share/${APPLICATION_NAME}/pdf-tools")
  set(chandra_helpers_build_dir "$<TARGET_FILE_DIR:${target_name}>/share/${APPLICATION_NAME}/chandra")
endif()
add_custom_command(
    TARGET ${target_name}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${pdf_helpers_build_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SCANTAILOR_PDF_HELPER_FILES}
            "${pdf_helpers_build_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/scripts/pdf/README.md" "${pdf_helpers_build_dir}"
    COMMENT "Copy PDF helper scripts beside the application"
    VERBATIM)
add_custom_command(
    TARGET ${target_name}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${chandra_helpers_build_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SCANTAILOR_CHANDRA_HELPER_FILES}
            "${chandra_helpers_build_dir}"
    COMMENT "Copy Chandra helper scripts beside the application"
    VERBATIM)
set_property(TARGET ${target_name} APPEND PROPERTY LINK_DEPENDS ${SCANTAILOR_CHANDRA_HELPER_FILES})

translation_sources(${target_name} ${gui_only_sources} ${gui_only_ui_files})

if (BUILD_TESTS)
  set(main_window_test_sources ${gui_only_sources})
  list(REMOVE_ITEM main_window_test_sources main.cpp)
  list_items_prepend(main_window_test_sources "${CMAKE_CURRENT_SOURCE_DIR}/")
  set(main_window_test_ui ${gui_only_ui_files})
  list_items_prepend(main_window_test_ui "${CMAKE_CURRENT_SOURCE_DIR}/")
  set(SCANTAILOR_QT_TEST_APP_SOURCES ${main_window_test_sources} ${main_window_test_ui} ${resource_files} PARENT_SCOPE)
endif()
