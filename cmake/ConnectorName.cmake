#
#  Copyright (C) 2013-2026 MariaDB Corporation plc
#
#  Redistribution and use is allowed according to the terms of the New
#  BSD license.
#  For details see the COPYING-CMAKE-SCRIPTS file.
#
MACRO(GET_CONNECTOR_PACKAGE_NAME name base_name)

SET (CONCAT_SIGN "-")
# check if we have 64bit
IF(SIZEOF_VOIDP EQUAL 8)
  SET(IS64 1)
ENDIF()

# Short distro name we gonna use in filename
SET(PREFIX_ubuntu "ubu")
SET(PREFIX_debian "deb")
SET(PREFIX_fedora "fedora") # keeping fedora
SET(PREFIX_rhel   "el")
SET(PREFIX_sles   "sles")

IF(CMAKE_OSX_ARCHITECTURES)
  SET(MACHINE_NAME "${CMAKE_OSX_ARCHITECTURES}")
  SET(PLATFORM_NAME "macos") # atm our packages have osx in names but tha is not right
ELSE()
  SET(MACHINE_NAME "${CMAKE_SYSTEM_PROCESSOR}")
  IF (CMAKE_SYSTEM_NAME STREQUAL "Windows")
    SET(PLATFORM_NAME "win")
    SET(CONCAT_SIGN "")
  ELSE()
    SET (PLATFORM_NAME ${CMAKE_SYSTEM_NAME})
    IF (PLATFORM_NAME STREQUAL "Linux")
      SET(ISLINUX 1)

      IF(NOT ${CMAKE_VERSION} VERSION_LESS "3.22.0")
        CMAKE_HOST_SYSTEM_INFORMATION(RESULT DISTRO_ID QUERY DISTRIB_ID)
        CMAKE_HOST_SYSTEM_INFORMATION(RESULT DISTRO_VERSION QUERY DISTRIB_VERSION_ID)
      ELSEIF(EXISTS "/etc/os-release")
        FILE(STRINGS "/etc/os-release" OS_RELEASE_LINES REGEX "^(ID|VERSION_ID)=")
        FOREACH(LINE IN LISTS OS_RELEASE_LINES)
          IF(LINE MATCHES "^ID=\"?([^\"]+)\"?")
              SET(DISTRO_ID "${CMAKE_MATCH_1}")
          ELSEIF(LINE MATCHES "^VERSION_ID=\"?([^\"]+)\"?")
              SET(DISTRO_VERSION "${CMAKE_MATCH_1}")
          ENDIF()
        ENDFOREACH()
      ENDIF()
      STRING(TOLOWER "${DISTRO_ID}" DISTRO_ID_LOWER)

      IF(DEFINED PREFIX_${DISTRO_ID_LOWER})
        SET(PLATFORM_NAME "${PREFIX_${DISTRO_ID_LOWER}}${DISTRO_VERSION}")
      ELSE()
        SET(PLATFORM_NAME "${DISTRO_ID_LOWER}${DISTRO_VERSION}")
      ENDIF()
    ENDIF()
  ENDIF()
ENDIF()

IF(MACHINE_NAME MATCHES "^(x86_64|AMD64)$")
  IF(PLATFORM_NAME MATCHES "win")
    SET(MACHINE_NAME "amd64") # For windows we need only to add 64
  ELSE()
    #SET(MACHINE_NAME "amd64") # x86_64 for rhel (and sles?)
  ENDIF()
ELSEIF(MACHINE_NAME MATCHES "^(aarch64|arm64|ARM64)$")
  IF(PLATFORM_NAME MATCHES "^(win|macos)")
    SET(MACHINE_NAME "arm64")
  ELSE()
    # Linux - the same as in the rpm packages(and in uname)
    SET(MACHINE_NAME "aarch64")
  ENDIF()
ELSEIF(MACHINE_NAME TARGET_ARCH MATCHES "^(i[3-6]86|x86)$")
  SET(MACHINE_NAME "32")    # it can be only Windows and nothing else ever emerge. For windows - we need only32
ENDIF()

# Get revision number
IF(WITH_REVNO)
  EXECUTE_PROCESS(COMMAND git log -n 1 --pretty="%h"
                  OUTPUT_VARIABLE revno)
  STRING(REPLACE "\n" "" revno ${revno})
ENDIF()

IF(${revno})
  SET(product_name "${base_name}-${CPACK_PACKAGE_VERSION}-r${revno}-${PLATFORM_NAME}${CONCAT_SIGN}${MACHINE_NAME}")
ELSE()
  IF(PACKAGE_PLATFORM_SUFFIX)
    # The suffix is given from the outside(e.g. by CI, as "rhel9"), and replaces the platform part of the name. It normally does
    # not tell the architecture, and the same suffix is used for all architectures of the platform, thus the packages
    # for them would get the same name. So the architecture is added, unless the suffix already has it
    IF(PACKAGE_PLATFORM_SUFFIX MATCHES "(x86_64|amd64|x64|aarch64|arm64|i[3-6]86|x86)")
      SET(product_name "${base_name}-${CPACK_PACKAGE_VERSION}${QUALITY_SUFFIX}-${PACKAGE_PLATFORM_SUFFIX}")
    ELSE()
      SET(product_name "${base_name}-${CPACK_PACKAGE_VERSION}${QUALITY_SUFFIX}-${PACKAGE_PLATFORM_SUFFIX}-${MACHINE_NAME}")
    ENDIF()
  ELSE()
    SET(product_name "${base_name}-${CPACK_PACKAGE_VERSION}${QUALITY_SUFFIX}-${PLATFORM_NAME}${CONCAT_SIGN}${MACHINE_NAME}")
  ENDIF()
ENDIF()

STRING(TOLOWER ${product_name} ${name})
ENDMACRO()
