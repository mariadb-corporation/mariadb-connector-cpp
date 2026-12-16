# ************************************************************************************
#   Copyright (C) 2013,2025 MariaDB Corporation plc
#
#   This library is free software; you can redistribute it and/or
#   modify it under the terms of the GNU Library General Public
#   License as published by the Free Software Foundation; either
#   version 2.1 of the License, or (at your option) any later version.
#
#   This library is distributed in the hope that it will be useful,
#   but WITHOUT ANY WARRANTY; without even the implied warranty of
#   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
#   Library General Public License for more details.
#
#   You should have received a copy of the GNU Library General Public
#   License along with this library; if not see <http://www.gnu.org/licenses>
#   or write to the Free Software Foundation, Inc.,
#   51 Franklin St., Fifth Floor, Boston, MA 02110, USA
# *************************************************************************************/

IF(APPLE)
  # productbuild packaging stuff 
  CMAKE_MINIMUM_REQUIRED(VERSION 3.23)
ELSE()
  CMAKE_MINIMUM_REQUIRED(VERSION 3.10)
ENDIF()
CMAKE_POLICY(SET CMP0048 NEW)
IF (WITH_MSAN)
  # MSAN fails with this policy set to NEW
  CMAKE_POLICY(SET CMP0056 OLD)
ENDIF()
SET(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# not sure what to do here with versioning
PROJECT(mariadb_connector_cpp
        VERSION 1.1.10
#        DESCRIPTION "MariaDB Connector/C++"
        LANGUAGES CXX C)

IF(CMAKE_COMPILER_IS_GNUCC AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 4.8)
  MESSAGE(FATAL_ERROR "GCC version >=4.8 is required")
ENDIF()

SET(MACPP_VERSION_QUALITY "ga") #Empty also means GA
SET(MACPP_VERSION "1.01.0010")
SET(MARIADB_DEFAULT_PLUGINS_SUBDIR "plugin")

# For C/C
IF(CMAKE_VERSION VERSION_LESS "3.1")
  IF(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    SET (CMAKE_C_FLAGS ${CMAKE_C_FLAGS} "-std=gnu99 ${CMAKE_C_FLAGS}")
  ENDIF()
ELSE()
  SET(CMAKE_C_STANDARD 99)
ENDIF()

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)

SET(PRODUCT_NAME "MariaDB C++ Connector(mini)")
SET(PRODUCT_MANUFACTURER "MariaDB")
SET(PRODUCT_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
SET(PRODUCT_SERIES "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}")

GET_PROPERTY(MAODBC_LANGUAGES GLOBAL PROPERTY ENABLED_LANGUAGES)
# We don't need RC for what we need MAODBC_LANGUAGES for
LIST(REMOVE_ITEM MAODBC_LANGUAGES "RC")

SET(LIBRARY_NAME "mariadbcpp")

SET (MACPP_SOURCES 
                          class/Results.cpp
                          class/TextRow.cpp
                          class/BinRow.cpp
                          class/ClientSidePreparedStatement.cpp
                          class/ServerSidePreparedStatement.cpp
                          class/SSPSDirectExec.cpp
                          class/ClientPrepareResult.cpp
                          class/ServerPrepareResult.cpp
                          class/CmdInformationSingle.cpp
                          class/CmdInformationMultiple.cpp
                          class/CmdInformationBatch.cpp
                          class/ColumnDefinition.cpp
                          class/ResultSetText.cpp
                          class/ResultSetBin.cpp
                          class/ResultSetMetaData.cpp
                          class/Parameter.cpp
                          class/Protocol.cpp
                          class/StoredResults.cpp
                          interface/PreparedStatement.cpp
                          interface/Row.cpp
                          interface/ResultSet.cpp
                          interface/PrepareResult.cpp
                          interface/Exception.cpp
                          template/CArray.cpp
     )

IF(WIN32)
  SET(MACPP_SOURCES ${MACPP_SOURCES}
                          class/SQLString.h
                          class/Results.h
                          class/TextRow.h
                          class/BinRow.h
                          class/ClientSidePreparedStatement.h
                          class/ServerSidePreparedStatement.h
                          class/SSPSDirectExec.h
                          class/ClientPrepareResult.h
                          class/ServerPrepareResult.h
                          class/CmdInformationSingle.h
                          class/CmdInformationMultiple.h
                          class/CmdInformationBatch.h
                          class/ColumnDefinition.h
                          class/ResultSetText.h
                          class/ResultSetBin.h
                          class/ResultSetMetaData.h
                          class/Parameter.h
                          class/Protocol.h
                          class/StoredResults.h
                          class/ChunkArena.h
                          class/RowsCache.h
                          class/ResultBind.h
                          interface/PreparedStatement.h
                          interface/PrepareResult.h
                          interface/Row.h
                          interface/ResultSet.h
                          interface/CmdInformation.h
                          interface/Exception.h
                          template/CArray.h
                   ####H####
                       )
ENDIF()

IF(WIN32)
  ADD_DEFINITIONS(-D_CRT_SECURE_NO_WARNINGS -D_SCL_SECURE_NO_WARNINGS -DWIN32_LEAN_AND_MEAN)
ENDIF()

# mini builds only the object library - i.e. it just verifies that the sources compile. C/C is not built here,
# only its headers are needed
IF(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/libmariadb/include)
  INCLUDE_DIRECTORIES(${CMAKE_CURRENT_SOURCE_DIR}/libmariadb/include)
ELSEIF(NOT WIN32)
  INCLUDE_DIRECTORIES(/usr/include/mariadb /usr/include/mysql)
ENDIF()
INCLUDE_DIRECTORIES(${CMAKE_CURRENT_SOURCE_DIR})
INCLUDE_DIRECTORIES(${CMAKE_CURRENT_SOURCE_DIR}/class)
INCLUDE_DIRECTORIES(${CMAKE_CURRENT_SOURCE_DIR}/interface)
INCLUDE_DIRECTORIES(${CMAKE_CURRENT_SOURCE_DIR}/template)

IF(NOT CMAKE_BUILD_TYPE)
  SET(CMAKE_BUILD_TYPE "RelWithDebInfo")
ENDIF()

ADD_LIBRARY(${LIBRARY_NAME}_obj OBJECT ${MACPP_SOURCES})
IF(UNIX)
  SET_TARGET_PROPERTIES(${LIBRARY_NAME}_obj PROPERTIES COMPILE_FLAGS "${CMAKE_SHARED_LIBRARY_C_FLAGS}")
ENDIF()
IF(WIN32 AND NOT MINGW)
  TARGET_COMPILE_DEFINITIONS(${LIBRARY_NAME}_obj PRIVATE "MARIADB_EXPORTED=__declspec(dllexport)")
ENDIF()
