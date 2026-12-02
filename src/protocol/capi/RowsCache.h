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


#ifndef _ROWSCACHE_H_
#define _ROWSCACHE_H_

#include <algorithm>
#include <cstddef>
#include <deque>

#include "CArray.hpp"

namespace sql
{
namespace mariadb
{
namespace capi
{

/* Memory storage for the rows data cached by a binary resultset. Rows are only appended, and the memory they
   take is not individually released - all of it is freed by clear(), or recycled by rewind().
   Memory consists of chunks, that never move once allocated, thus pointers returned by alloc*() stay valid until
   clear()/rewind(). std::deque is used for the chunks, because sql::bytes can't be moved(and copy is deep), and
   the deque does not relocate its elements on growth */
class RowsCache
{
  static constexpr std::size_t DEFAULT_CHUNK_SIZE= 16384;

  std::deque<sql::bytes> chunks;
  // Number of bytes already taken from the last chunk
  std::size_t used= 0;

public:
  /* Returns memory for n bytes. Never null - zero length request still gets 1 byte, so that empty(but not NULL)
     values can be distinguished by pointers */
  char* alloc(std::size_t n)
  {
    n= std::max<std::size_t>(n, 1);
    if (chunks.empty() || static_cast<std::size_t>(chunks.back().length) - used < n) {
      chunks.emplace_back(static_cast<int64_t>(std::max(n, DEFAULT_CHUNK_SIZE)));
      used= 0;
    }
    char* ptr= chunks.back().arr + used;
    used+= n;
    return ptr;
  }

  /* Same as alloc(), but if a new chunk is needed, it is exactly n bytes big. Good for the cases when the total
     size is known upfront, so no memory is wasted */
  char* allocBlock(std::size_t n)
  {
    n= std::max<std::size_t>(n, 1);
    chunks.emplace_back(static_cast<int64_t>(n));
    used= n;
    return chunks.back().arr;
  }

  /* Invalidates all previously allocated memory, but keeps the first chunk for the reuse. For the cases, when
     the cached rows are replaced by other rows(forward only streaming) */
  void rewind()
  {
    if (chunks.size() > 1) {
      chunks.erase(chunks.begin() + 1, chunks.end());
    }
    used= 0;
  }

  void clear()
  {
    chunks.clear();
    used= 0;
  }
};

}
}
}
#endif
