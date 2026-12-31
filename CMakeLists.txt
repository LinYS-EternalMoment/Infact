cmake_minimum_required(VERSION 3.10)
project(Infact CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(showcool
  src/isa.cpp
  src/vm.cpp
  src/host.cpp
  src/asm.cpp
  src/disasm.cpp
  src/showcool.cpp)

if(MINGW)
  target_link_options(showcool PRIVATE -static-libgcc -static-libstdc++)
endif()

# assemble the kernel and the examples into the virtual disk
add_custom_target(images ALL
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/os/kernel.inf ${CMAKE_SOURCE_DIR}/disk/kernel.bin
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/examples/hello.inf ${CMAKE_SOURCE_DIR}/disk/hello.bin
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/examples/fib.inf ${CMAKE_SOURCE_DIR}/disk/fib.bin
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/examples/echo.inf ${CMAKE_SOURCE_DIR}/disk/echo.bin
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/examples/colors.inf ${CMAKE_SOURCE_DIR}/disk/colors.bin
  COMMAND showcool --asm ${CMAKE_SOURCE_DIR}/examples/crash.inf ${CMAKE_SOURCE_DIR}/disk/crash.bin
  DEPENDS showcool
  COMMENT "Assembling the InFact OS kernel and example programs")
