if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

get_filename_component(_dir "${EXE}" DIRECTORY)
file(GLOB _dlls "${_dir}/*.dll")
file(GET_RUNTIME_DEPENDENCIES
        EXECUTABLES ${EXE}
        LIBRARIES ${_dlls}
        DIRECTORIES ${SEARCH_DIRS}
        RESOLVED_DEPENDENCIES_VAR _resolved
        UNRESOLVED_DEPENDENCIES_VAR _unresolved
        PRE_EXCLUDE_REGEXES "api-ms-.*" "ext-ms-.*"
        POST_EXCLUDE_REGEXES ".*[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\].*")
foreach(_f IN LISTS _resolved)
    file(COPY "${_f}" DESTINATION "${_dir}")
endforeach()
if(_unresolved)
    message(WARNING "Не найдены зависимости: ${_unresolved}")
endif()