set(internal_arguments "")
if(DEFINED INTERNAL)
    set(internal_arguments --internal ${INTERNAL})
endif()
if(DEFINED FOLDERS)
    list(APPEND internal_arguments --folders ${FOLDERS})
endif()
if(DEFINED CUES)
    list(APPEND internal_arguments --cues ${CUES})
endif()
execute_process(
    COMMAND ${PYTHON} ${INDEXER} --music ${MUSIC} ${internal_arguments} --output ${OUTPUT}
    RESULT_VARIABLE indexed
    OUTPUT_QUIET
)
if(NOT indexed EQUAL 0)
    message(FATAL_ERROR "the indexer failed on ${MUSIC}")
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E compare_files ${OUTPUT} ${EXPECTED}
    RESULT_VARIABLE different
)
if(NOT different EQUAL 0)
    message(FATAL_ERROR "out of date: ${EXPECTED}")
endif()
if(DEFINED CUES)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E compare_files ${CUES} ${EXPECTED_CUES}
        RESULT_VARIABLE different
    )
    if(NOT different EQUAL 0)
        message(FATAL_ERROR "out of date: ${EXPECTED_CUES}")
    endif()
endif()
