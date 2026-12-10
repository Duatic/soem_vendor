cmake_minimum_required(VERSION 3.15)
project(soem_vendor C)

find_package(ament_cmake REQUIRED)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "soem_vendor supports Linux only (SOEM's Linux network layer and the slave_info tool)")
endif()

# SOEM v1.4.0 with our changes, vendored in SOEM/ (see UPSTREAM.md)
set(SOEM_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/SOEM)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra")
set(OS_LIBS pthread rt)

file(GLOB SOEM_SOURCES CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/soem/*.c)
file(GLOB OSAL_SOURCES CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/osal/linux/*.c)
file(GLOB OSHW_SOURCES CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/oshw/linux/*.c)

add_library(soem_vendor SHARED
    ${SOEM_SOURCES}
    ${OSAL_SOURCES}
    ${OSHW_SOURCES}
)
add_library(soem_vendor::soem_vendor ALIAS soem_vendor)

set_target_properties(soem_vendor PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(soem_vendor PUBLIC
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/soem>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/osal>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/osal/linux>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/oshw/linux>
  # Only a single INSTALL_INTERFACE entry as all files are put into the same directory of the vendor package
  $<INSTALL_INTERFACE:include>
)

target_link_libraries(soem_vendor
    ${OS_LIBS}
)

ament_export_targets(export_soem_vendor HAS_LIBRARY_TARGET)

install(TARGETS soem_vendor
        EXPORT export_soem_vendor
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
        RUNTIME DESTINATION bin
)

install(
  EXPORT export_soem_vendor
  NAMESPACE soem_vendor::
  DESTINATION share/${PROJECT_NAME}/cmake
)

# The exported headers
file(GLOB SOEM_HEADERS CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/soem/*.h)
file(GLOB OSAL_HEADERS CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/osal/osal.h ${SOEM_SOURCE_DIR}/osal/linux/*.h)
file(GLOB OSHW_HEADERS CONFIGURE_DEPENDS ${SOEM_SOURCE_DIR}/oshw/linux/*.h)
set(EXPORTED_HEADERS ${SOEM_HEADERS} ${OSAL_HEADERS} ${OSHW_HEADERS})

# The headers are only read below (file(READ) at configure time): configure again when one of them changes, so that the
# installed copies are updated
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EXPORTED_HEADERS})

# SOEM does not put its headers into a project folder: they include each other as #include "some_header.h", while users
# of this package write #include "soem_vendor/some_header.h". So the local includes of every exported header are
# rewritten to the prefixed form in the installed copies.
set(EXPORTED_NAMES)
foreach(FILE ${EXPORTED_HEADERS})
    get_filename_component(FILE_NAME ${FILE} NAME)
    list(APPEND EXPORTED_NAMES ${FILE_NAME})
endforeach()

set(FIXED_INCLUDES)
foreach(FILE ${EXPORTED_HEADERS})
    get_filename_component(FILE_NAME ${FILE} NAME)
    file(READ ${FILE} CONTENT)
    foreach(NAME ${EXPORTED_NAMES})
        string(REPLACE "\"${NAME}\"" "\"soem_vendor/${NAME}\"" CONTENT "${CONTENT}")
        string(REPLACE "<${NAME}>" "\"soem_vendor/${NAME}\"" CONTENT "${CONTENT}")
    endforeach()
    file(WRITE "${CMAKE_BINARY_DIR}/fixed_includes/${FILE_NAME}" "${CONTENT}")
    list(APPEND FIXED_INCLUDES "${CMAKE_BINARY_DIR}/fixed_includes/${FILE_NAME}")
endforeach()

# All headers go into the same folder, as in SOEM itself
install(FILES ${FIXED_INCLUDES}
    DESTINATION include/soem_vendor
)

# Build the slave info tool which can be very useful for debugging
add_executable(slave_info ${SOEM_SOURCE_DIR}/test/linux/slaveinfo/slaveinfo.c)
target_include_directories(slave_info PUBLIC
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/soem>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/osal>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/osal/linux>
  $<BUILD_INTERFACE:${SOEM_SOURCE_DIR}/oshw/linux>
  # Only a single INSTALL_INTERFACE entry as all files are put into the same directory of the vendor package
  $<INSTALL_INTERFACE:include>
)
target_link_libraries(slave_info soem_vendor)
install(TARGETS slave_info
   DESTINATION lib/${PROJECT_NAME})

# Binary packages carry the license texts, SOEM's included
install(FILES LICENSE DESTINATION share/${PROJECT_NAME})
install(FILES ${SOEM_SOURCE_DIR}/LICENSE DESTINATION share/${PROJECT_NAME} RENAME LICENSE.SOEM)
ament_export_include_directories(include)

ament_package()
