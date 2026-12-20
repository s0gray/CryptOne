# End-to-end test of the cryptone CLI, run by ctest:
#   cmake -DCRYPTONE=<path to cryptone> -DWORK=<scratch dir> -P cli_smoke.cmake
# Machine 1 creates a vault and stores files on two backends; machine 2 opens
# the vault from one backend with the password and gets the files back.

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/cloud1" "${WORK}/cloud2" "${WORK}/src/sub" "${WORK}/out")
file(WRITE "${WORK}/src/hello.txt" "hello vault")
file(WRITE "${WORK}/src/sub/data.txt" "nested data")

set(ENV{CRYPTONE_PASSWORD} "smoke password")
set(ENV{CRYPTONE_NEW_PASSWORD} "smoke password")

function(cryptone)
    execute_process(COMMAND "${CRYPTONE}" ${ARGN}
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    message("$ cryptone ${ARGN}\n${out}${err}")
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "cryptone ${ARGN} failed with ${rc}")
    endif()
    set(LAST_OUTPUT "${out}" PARENT_SCOPE)
endfunction()

function(cryptone_fails)
    execute_process(COMMAND "${CRYPTONE}" ${ARGN}
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    message("$ cryptone ${ARGN}  (expected to fail)\n${out}${err}")
    if(rc EQUAL 0)
        message(FATAL_ERROR "cryptone ${ARGN} should have failed")
    endif()
endfunction()

set(M1 --vault "${WORK}/machine1")
set(M2 --vault "${WORK}/machine2")

cryptone(${M1} init --kdf interactive)
cryptone(${M1} backend add cloud1 "${WORK}/cloud1")
cryptone(${M1} backend add cloud2 "${WORK}/cloud2")
cryptone(${M1} backend ls)
cryptone(${M1} add "${WORK}/src" /backup)
cryptone(${M1} ls / -r)
if(NOT LAST_OUTPUT MATCHES "hello.txt" OR NOT LAST_OUTPUT MATCHES "sub/data.txt")
    message(FATAL_ERROR "ls does not show the added files")
endif()
cryptone(${M1} unlock)
cryptone(${M1} slot add-keyfile "${WORK}/usb/cryptone.key" --label usb)
cryptone(${M1} slot ls)
cryptone(${M1} replicas /backup/sub 1)

set(ENV{CRYPTONE_PASSWORD} "wrong password")
cryptone_fails(${M1} ls)
cryptone_fails(${M2} open "${WORK}/cloud2")
set(ENV{CRYPTONE_PASSWORD} "smoke password")

# machine 2: open from one cloud folder, password only
cryptone(${M2} open "${WORK}/cloud2" --name cloud2)
cryptone(${M2} get /backup "${WORK}/out")
file(READ "${WORK}/out/backup/hello.txt" a)
file(READ "${WORK}/out/backup/sub/data.txt" b)
if(NOT a STREQUAL "hello vault" OR NOT b STREQUAL "nested data")
    message(FATAL_ERROR "restored files differ")
endif()
cryptone_fails(${M2} get /backup/hello.txt "${WORK}/out/backup/hello.txt")

# the key file opens the vault too
set(ENV{CRYPTONE_PASSWORD} "")
cryptone(${M1} --keyfile "${WORK}/usb/cryptone.key" rm /backup/sub -r)
cryptone(${M1} --keyfile "${WORK}/usb/cryptone.key" ls -r)
if(LAST_OUTPUT MATCHES "data.txt")
    message(FATAL_ERROR "rm did not remove the folder")
endif()
