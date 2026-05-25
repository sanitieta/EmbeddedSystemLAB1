cmake_minimum_required(VERSION 3.20)
project(exp1 C ASM)

include_directories(
  ${CMAKE_SOURCE_DIR}/inc
  ${CMAKE_SOURCE_DIR}/driverlib
  ${CMAKE_SOURCE_DIR}/RTE/Device/TM4C1294NCPDT
  ${CMAKE_SOURCE_DIR}/RTE/_Target_1
  ${CMAKE_SOURCE_DIR}
)

add_definitions(
  -DTARGET_IS_TM4C129_RA1
  -DPART_TM4C1294NCPDT
  -D__FPU_USED=1
)
file(GLOB_RECURSE TIDRIVER "driverlib/*.c")
add_executable(${PROJECT_NAME}
  exp1-1.c
  main.c
  RTE/Device/TM4C1294NCPDT/startup_TM4C129.s
  RTE/Device/TM4C1294NCPDT/system_TM4C129.c
  ${TIDRIVER}
)
