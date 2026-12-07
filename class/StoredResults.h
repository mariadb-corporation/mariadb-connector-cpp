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

#ifndef _STOREDRESULTS_H_
#define _STOREDRESULTS_H_

#include <mutex>
#include <unordered_map>

#include "mysql.h"

namespace mariadb
{
class ResultSetBin;

/* Registry of binary resultsets, whose rows are still owned by the C/C statement handle(i.e. they have been
   read with mysql_stmt_store_result, but have not been copied to the connector's memory).
   Those rows stop being accessible once the handle is executed again, closed, or its connection is
   closed/reset. Thus everything doing that has to call cache/cacheAll first, to make affected resultsets to copy
   their data. That is also what makes it safe to share the handle between statements via PS cache - the statement
   that has taken the handle from the cache can execute it, while the resultset of the previous one is still open.

   The object is owned by the protocol. The protocol's destructor calls cacheAll, which makes all registered
   resultsets to copy their data and to forget the registry, so a resultset never uses it after the protocol is gone */
class StoredResults
{
  // Held while resultsets are being cached, so a resultset can't be destroyed in the middle of that - its destructor
  // waits in remove(). Thus nothing called from there may use this object - the resultset is already unregistered
  std::mutex lock;
  std::unordered_map<MYSQL_STMT*, ResultSetBin*> pending;

  static void makeLocal(ResultSetBin* rs);

public:
  void add(MYSQL_STMT* stmt, ResultSetBin* rs);
  void remove(MYSQL_STMT* stmt, ResultSetBin* rs);
  /* Makes resultset of the stmt(if any) to copy its data */
  void cache(MYSQL_STMT* stmt);
  /* Makes all registered resultsets to copy their data */
  void cacheAll();
};

}
#endif
