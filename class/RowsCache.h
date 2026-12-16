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

#include "ChunkArena.h"

namespace mariadb
{

/* Memory storage for the rows data cached by a resultset. Rows are only appended, and the memory they
   take is not individually released - all of it is freed by clear(), or recycled by rewind(). See ChunkArena */
typedef ChunkArena RowsCache;

}
#endif
