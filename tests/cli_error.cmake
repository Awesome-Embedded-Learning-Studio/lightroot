# Runs one bad-argument case: nonzero exit plus the expected parse keyword
# in stdout+stderr, so a bare failure code cannot mask a wrong message.
execute_process(COMMAND "${BIN}" ${ARGS}
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
set(text "${out}${err}")
if(NOT code EQUAL 1)
    message(FATAL_ERROR "expected exit 1, got ${code}, for: ${ARGS}\n${text}")
endif()
string(FIND "${text}" "${KEYWORD}" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "output missing '${KEYWORD}' for: ${ARGS}\n${text}")
endif()
