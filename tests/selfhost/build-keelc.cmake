# Builds keelc/ once for the selfhost tests (KEEL-136): `ctest` runs this as the setup of the
# fixture `keelc`, and lex-, parse-, resolve- and check-diff.ktest use the binary it leaves in DIR
# (ktest's %{keelc}). Building keelc proves every obligation and takes minutes; it was done once
# per test before. DIR is kept between runs, so its proof cache is too.
#   cmake -D keel=PATH -D source=KEELC_DIR -D dir=DIR -P build-keelc.cmake
foreach(v keel source dir)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "build-keelc.cmake needs -D ${v}=...")
    endif()
endforeach()
file(REMOVE_RECURSE ${dir}/src ${dir}/.keel/build)
file(MAKE_DIRECTORY ${dir})
file(COPY ${source}/keel.toml ${source}/src DESTINATION ${dir})
execute_process(COMMAND ${keel} -C ${dir} build -q RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "keelc did not build (keel build exited ${status})")
endif()
if(NOT EXISTS ${dir}/.keel/build/keelc)
    message(FATAL_ERROR "keel build left no ${dir}/.keel/build/keelc")
endif()
