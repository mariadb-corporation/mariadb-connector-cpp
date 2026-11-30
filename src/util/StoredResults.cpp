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


#include "StoredResults.h"

namespace sql
{
namespace mariadb
{
  void StoredResults::makeLocal(SelectResultSet* rs)
  {
    try {
      rs->cacheCompleteLocally();
    }
    catch (std::exception&) {
      // Nothing we can do here about it
    }
  }

  
  void StoredResults::add(capi::MYSQL_STMT* stmt, SelectResultSet* rs)
  {
    std::lock_guard<std::recursive_mutex> guard(lock);
    auto it= pending.find(stmt);

    if (it != pending.end()) {
      SelectResultSet* previous= it->second;
      if (previous == rs) {
        return;
      }
      // Normally should not happen - whatever makes previous result unavailable, has to care about its caching
      pending.erase(it);
      makeLocal(previous);
    }
    pending.emplace(stmt, rs);
  }


  void StoredResults::remove(capi::MYSQL_STMT* stmt, SelectResultSet* rs)
  {
    std::lock_guard<std::recursive_mutex> guard(lock);
    auto it= pending.find(stmt);

    if (it != pending.end() && it->second == rs) {
      pending.erase(it);
    }
  }

  /* Makes resultset of the stmt(if any) to copy its data */
  void StoredResults::cache(capi::MYSQL_STMT* stmt)
  {
    std::lock_guard<std::recursive_mutex> guard(lock);
    if (pending.empty()) {
      return;
    }
    auto it= pending.find(stmt);

    if (it != pending.end()) {
      SelectResultSet* rs= it->second;
      pending.erase(it);
      makeLocal(rs);
    }
  }

  /* Makes all registered resultsets to copy their data */
  void StoredResults::cacheAll()
  {
    std::lock_guard<std::recursive_mutex> guard(lock);
    if (pending.empty()) {
      return;
    }
    std::vector<SelectResultSet*> all;

    all.reserve(pending.size());
    for (auto& it : pending) {
      all.push_back(it.second);
    }
    pending.clear();
    for (auto rs : all) {
      makeLocal(rs);
    }
  }

namespace Shared
{
  typedef std::shared_ptr<sql::mariadb::StoredResults> StoredResults;
}

}
}
