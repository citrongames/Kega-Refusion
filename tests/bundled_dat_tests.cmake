# Keep ordinary tests independent of shipped data. Recreate the portable layout.
get_filename_component(program "${TEST_PROGRAM}" NAME)
set(stage "${CMAKE_CURRENT_BINARY_DIR}/bundled-dat-test")
file(MAKE_DIRECTORY "${stage}/docs")
file(COPY "${TEST_PROGRAM}" DESTINATION "${stage}")
file(COPY "${DATABASES}" DESTINATION "${stage}/docs")
set(ENV{QT_QPA_PLATFORM} "offscreen")
execute_process(COMMAND "${stage}/${program}" --bundled COMMAND_ERROR_IS_FATAL ANY)
