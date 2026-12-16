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


#ifndef _CHUNKARENA_H_
#define _CHUNKARENA_H_

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <deque>

#include "CArray.h"

namespace mariadb
{

/* Memory arena for the data that lives together, and is released together: cached rows of a resultset, names of the columns
   etc. Memory is only appended, and what is taken is not individually released - all of it is freed by clear(), or recycled
   by rewind(). Memory consists of chunks, that never move once allocated, thus pointers returned by alloc*()/copy*() stay valid
   until clear()/rewind(). std::deque is used for the chunks, because bytes can't be moved(and copy is deep), and
   the deque does not relocate its elements on growth.
   Not thread safe */
class ChunkArena
{
  static constexpr std::size_t DEFAULT_CHUNK_SIZE= 16384;

  std::deque<bytes> chunks;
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

  /* Copies n bytes from src to the arena. Returns the copy */
  char* copy(const char* src, std::size_t n)
  {
    char* ptr= alloc(n);
    if (n > 0) {
      std::memcpy(ptr, src, n);
    }
    return ptr;
  }

  /* Copies the null terminated string, including the terminating null. Returns the copy */
  char* copyz(const char* src)
  {
    return copy(src, std::strlen(src) + 1);
  }

  /* Invalidates all previously allocated memory, but keeps the first chunk for the reuse. For the cases, when
     the stored data is replaced by other data(e.g. forward only streaming, or re-execution of a statement) */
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
#endif
