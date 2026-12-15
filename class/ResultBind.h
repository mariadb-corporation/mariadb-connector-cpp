/************************************************************************************
   Copyright (C) 2026 MariaDB Corporation plc

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public
   License as published by the Free Software Foundation; either
   version 2.1 of the License, or (at your option) any later version.

   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public
   License along with this library; if not see <http://www.gnu.org/licenses>
   or write to the Free Software Foundation, Inc.,
   51 Franklin St., Fifth Floor, Boston, MA 02110, USA
*************************************************************************************/


#ifndef _RESULTBIND_H_
#define _RESULTBIND_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "mysql.h"

#include "ColumnDefinition.h"

namespace mariadb
{
// Defined in Parameter.cpp. Size of the C representation of fixed size types, <= 0 for others
long getTypeBinLength(enum_field_types type);

/* Array of MYSQL_BIND used to fetch rows of a binary resultset, and the buffers the bind elements point to.
   All buffers are parts of a single allocation. The object is owned by the ServerPrepareResult, so it can be
   reused if the prepared statement is executed again - the memory is reallocated only if it has grown too small.
   Since stmt handle is bound to the elements, the object can serve only one(the latest) resultset of the handle */
struct ResultBind
{
  // Elements' length/is_null/error point to the elements' own members, thus the vector must not be reallocated
  std::vector<MYSQL_BIND> bind;
  std::unique_ptr<uint8_t[]> mem;
  std::size_t capacity= 0;

  /* Size of the buffer C/C should write column's value to. Fixed size types have it predefined, for the
     others it is the max length(if known) or the field length */
  static std::size_t bufferLength(const ColumnDefinition& columnInfo)
  {
    long binSize= getTypeBinLength(columnInfo.getColumnType());
    if (binSize > 0) {
      return static_cast<std::size_t>(binSize);
    }
    uint32_t len= columnInfo.getLength(), maxLen= columnInfo.getMaxLength();
    return maxLen != 0 && maxLen < len ? maxLen : len;
  }

  /* Total length of the buffers required to fetch a row - i.e. the max length a row data can have */
  static std::size_t getRowCommonLength(const std::vector<ColumnDefinition>& columns)
  {
    std::size_t total= 0;
    for (auto& columnInfo : columns) {
      total+= bufferLength(columnInfo);
    }
    return total;
  }

  /* Length of the data of the column in the current row, as it was written by C/C. 0 for NULL */
  static std::size_t valueLength(const MYSQL_BIND& b)
  {
    if (b.is_null_value != '\0') {
      return 0;
    }
    // C/C resets length for fixed size types, so we need to use buffer_length in such case as it
    // should be equal to the that fixed size. Also, we need to keep in mind evil servers that can
    // forge metadata and send as length that is greater than buffer_length.
    return b.length_value && b.length_value < b.buffer_length ? b.length_value : b.buffer_length;
  }

  /* (Re)initializes the bind array and its buffers for the columns. The result still has to be bound to the stmt */
  void setup(const std::vector<ColumnDefinition>& columns)
  {
    std::size_t needed= std::max<std::size_t>(getRowCommonLength(columns), 1);
    if (capacity < needed) {
      mem.reset(new uint8_t[needed]);
      capacity= needed;
    }
    bind.assign(columns.size(), MYSQL_BIND());
    uint8_t* bufPtr= mem.get();

    for (std::size_t i= 0; i < columns.size(); ++i) {
      MYSQL_BIND& b= bind[i];
      auto& columnInfo= columns[i];

      b.buffer_type= static_cast<enum_field_types>(columnInfo.getColumnType());
      if (b.buffer_type == MYSQL_TYPE_VARCHAR) {
        b.buffer_type= MYSQL_TYPE_STRING;
      }
      b.buffer_length= static_cast<unsigned long>(bufferLength(columnInfo));
      b.buffer=        bufPtr;
      bufPtr+=         b.buffer_length;
      b.length=        &b.length_value;
      b.is_null=       &b.is_null_value;
      b.error=         &b.error_value;
    }
  }
};

}
#endif
