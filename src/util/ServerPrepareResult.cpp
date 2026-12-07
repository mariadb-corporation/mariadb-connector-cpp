/************************************************************************************
   Copyright (C) 2020, 2026 MariaDB Corporation plc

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


#include "ServerPrepareResult.h"

#include "Protocol.h"
#include "ColumnType.h"
#include "ColumnDefinition.h"
#include "parameters/ParameterSet.h"

#include "com/capi/ColumnDefinitionCapi.h"
#include "util/StoredResults.h"

namespace sql
{
namespace mariadb
{
  void paramRowUpdate(void* data, sql::mariadb::capi::MYSQL_BIND* bind, uint32_t row_nr);
}
}
struct st_mysql_bind;

extern "C"
{
  /*my_bool*/char paramRowUpdateCallback(void* data, struct st_mysql_bind* bind, unsigned int row_nr)
  {
    sql::mariadb::paramRowUpdate(data, reinterpret_cast<sql::mariadb::capi::MYSQL_BIND*>(bind), row_nr);
    return '\0';
  }
}

namespace sql
{
namespace mariadb
{
  ServerPrepareResult::~ServerPrepareResult()
  {
    if (statementId && statementId->mysql != nullptr) {
      unProxiedProtocol->getStoredResults()->cache(statementId);
    }
    if (metadata) {
      capi::mysql_free_result(metadata);
    }
    if (statementId) {
      // if connection has been already destroyed before - we are busted
      // Dirty hack - mysql is cleared in stmt handlers when conneciton is being closed. if that did not happen yet -
      // we are rather good to use proxy object - connection is closed by its destructor
      // Normally I would expect application to take care of that, and destroys statement objects before connection
      // Probably a good solution would be to have a weak pointer to the protocol
      if (statementId->mysql != nullptr) {
        try {
          // It can throw - bad idea in destructor.
          unProxiedProtocol->forceReleasePrepareStatement(statementId);
        }
        catch (std::exception& /*e*/) {
          // Can do nothing any more really. But would be good to log it, if logger was available.
        }

      }
      else {
        // If do this while connected and connection is busy - this can break the protocol
        capi::mysql_stmt_close(statementId);
      }
    }
  }
  /**
    * PrepareStatement Result object.
    *
    * @param sql query
    * @param statementId server statement Id.
    * @param columns columns information
    * @param parameters parameters information
    * @param unProxiedProtocol indicate the protocol on which the prepare has been done
    */
  /*ServerPrepareResult::ServerPrepareResult(
    const SQLString& _sql,
    capi::MYSQL_STMT* _statementId,
    std::vector<Shared::ColumnDefinition>& _columns,
    std::vector<Shared::ColumnDefinition>& _parameters,
    Protocol* _unProxiedProtocol)
    :
      columns(_columns)
    , parameters(_parameters)
    , sql(_sql)
    , inCache(false)
    , statementId(_statementId)
    , metadata(mysql_stmt_result_metadata(statementId))
    , unProxiedProtocol(_unProxiedProtocol)
  {
  }*/

  /**
  * PrepareStatement Result object.
  *
  * @param sql query
  * @param statementId server statement Id.
  * @param columns columns information
  * @param parameters parameters information
  * @param unProxiedProtocol indicate the protocol on which the prepare has been done
  */
  ServerPrepareResult::ServerPrepareResult(
    const SQLString& _sql,
    capi::MYSQL_STMT* _statementId,
    Protocol* _unProxiedProtocol)
    : sql(_sql)
    , statementId(_statementId)
    , metadata(mysql_stmt_result_metadata(statementId))
    , unProxiedProtocol(_unProxiedProtocol)
  {
    columns.reserve(mysql_stmt_field_count(statementId));
    for (uint32_t i= 0; i < mysql_stmt_field_count(statementId); ++i) {
      columns.emplace_back(new capi::ColumnDefinitionCapi(mysql_fetch_field_direct(metadata, i)));
    }

    parameters.reserve(mysql_stmt_param_count(statementId));
    for (uint32_t i= 0; i < mysql_stmt_param_count(statementId); ++i) {
      parameters.emplace_back();
    }
  }


  void ServerPrepareResult::reReadColumnInfo()
  {
    if (metadata) {
      capi::mysql_free_result(metadata);
    }
    metadata= mysql_stmt_result_metadata(statementId);
    columns.clear();
    for (uint32_t i= 0; i < mysql_stmt_field_count(statementId); ++i) {
      columns.emplace_back(new capi::ColumnDefinitionCapi(capi::mysql_fetch_field_direct(metadata, i)));
    }
  }


  std::shared_ptr<capi::ResultBind> ServerPrepareResult::getResultBind()
  {
    if (!resultBind) {
      resultBind.reset(new capi::ResultBind());
    }
    return resultBind;
  }


  void ServerPrepareResult::resetParameterTypeHeader()
  {
    this->paramBind.clear();

    if (parameters.size() > 0) {
      this->paramBind.resize(parameters.size());
    }
  }

  /**
    * Update information after a failover.
    *
    * @param statementId new statement Id
    * @param unProxiedProtocol the protocol on which the prepare has been done
    */
  void ServerPrepareResult::failover(capi::MYSQL_STMT* statementId, Shared::Protocol& unProxiedProtocol)
  {
    this->statementId= statementId;
    this->unProxiedProtocol= unProxiedProtocol.get();
    boundSetId= 0;
    resetParameterTypeHeader();
    this->shareCounter= 1;
    this->isBeingDeallocate= false;
  }


  /**
    * Increment share counter.
    *
    * @return true if can be used (is not been deallocate).
    */
  bool ServerPrepareResult::incrementShareCounter()
  {
    std::lock_guard<std::mutex> localScopeLock(lock);
    if (isBeingDeallocate) {
      return false;
    }
    ++shareCounter;
    return true;
  }

  void ServerPrepareResult::decrementShareCounter()
  {
    std::lock_guard<std::mutex> localScopeLock(lock);
    --shareCounter;
  }

  /**
    * Asked if can be deallocate (is not shared in other statement and not in cache) Set deallocate
    * flag to true if so.
    *
    * @return true if can be deallocate
    */
  bool ServerPrepareResult::canBeDeallocate()
  {
    std::lock_guard<std::mutex> localScopeLock(lock);

    if (shareCounter > 1 || isBeingDeallocate) {
      return false;
    }
    isBeingDeallocate= true;
    return true;
  }


  size_t ServerPrepareResult::getParamCount() const
  {
    return parameters.size();
  }

  // for unit test
  int32_t ServerPrepareResult::getShareCounter()
  {
    std::lock_guard<std::mutex> localScopeLock(lock);
    return shareCounter;
  }


  capi::MYSQL_STMT* ServerPrepareResult::getStatementId()
  {
    return statementId;
  }


  void ServerPrepareResult::resetStmtId()
  {
    statementId= nullptr;
  }


  const std::vector<Shared::ColumnDefinition>& ServerPrepareResult::getColumns() const
  {
    return columns;
  }

  const std::vector<Shared::ColumnDefinition>& ServerPrepareResult::getParameters() const
  {
    return parameters;
  }


  Protocol* ServerPrepareResult::getUnProxiedProtocol()
  {
    return unProxiedProtocol;
  }


  const SQLString& ServerPrepareResult::getSql() const
  {
    return sql;
  }


  const std::vector<capi::MYSQL_BIND>& ServerPrepareResult::getParameterTypeHeader() const
  {
    return paramBind;
  }


  void initBindStruct(capi::MYSQL_BIND& bind, const ParameterHolder& paramInfo)
  {
    const ColumnType& typeInfo= paramInfo.getColumnType();
    std::memset(&bind, 0, sizeof(bind));

    bind.buffer_type= static_cast<capi::enum_field_types>(typeInfo.getType());
    bind.is_null= &bind.is_null_value;
    if (paramInfo.isUnsigned()) {
      bind.is_unsigned = '\1';
    }
    
  }


  void ServerPrepareResult::bindParameters(ServerPrepareResult::ParamsetType& paramValue)
  {
    capi::MYSQL_BIND* ready= paramValue.getBind();

    if (ready != nullptr) {
      if (paramValue.hasLongData() || boundSetId != paramValue.getId() || boundVersion != paramValue.getBindVersion()) {
        capi::mysql_stmt_bind_param(statementId, ready);
        boundSetId= paramValue.getId();
        boundVersion= paramValue.getBindVersion();
      }
      return;
    }
    boundSetId= 0;
    if (paramBind.size() != parameters.size()) {
      paramBind.resize(parameters.size());
    }
    for (size_t i= 0; i < parameters.size(); ++i)
    {
      auto& bind= paramBind[i];

      std::memset(&bind, 0, sizeof(bind));
      bind.is_null= &bind.is_null_value;
      bindParameter(bind, *paramValue[i]);
    }
    capi::mysql_stmt_bind_param(statementId, paramBind.data());
  }


  void paramRowUpdate(void *data, capi::MYSQL_BIND* bind, uint32_t row_nr)
  {
    // Need this to silence ubsan cuz MYSQL_BIND and capi::MYSQL_BIND are different types for the compiler 
    //capi::MYSQL_BIND* bind= reinterpret_cast<capi::MYSQL_BIND*>(ccBind);
    static char indicator[]{'\0', capi::STMT_INDICATOR_NULL};
    ServerPrepareResult::ParamsetType& paramSet= (*static_cast<ServerPrepareResult::ParamsetArrType*>(data))[row_nr];
    std::size_t i= 0;
    
    for (auto& param : paramSet) {
      if (param->isNullData()) {
        bind[i].u.indicator= &indicator[1];
        ++i;
        continue;
      }
      bind[i].u.indicator = &indicator[0];
      if (param->isUnsigned()) {
        bind[i].is_unsigned = '\1';
      }

      bind[i].buffer = param->getValuePtr();
      bind[i].buffer_length = param->getValueBinLen();
      ++i;
    }
  }


  void ServerPrepareResult::bindParameters(ServerPrepareResult::ParamsetArrType& paramValue, const int16_t *type)
  {
    uint32_t i= 0;
    boundSetId= 0;
    resetParameterTypeHeader();
    for (auto& bind : paramBind)
    {
      // Initing with first row param data
      initBindStruct(bind, *paramValue.front()[i]);
      if (type != nullptr) {
        bind.buffer_type= static_cast<capi::enum_field_types>(type[i]);
      }
      ++i;
    }
    
    capi::mysql_stmt_attr_set(statementId, capi::STMT_ATTR_CB_USER_DATA, &paramValue);
    capi::mysql_stmt_attr_set(statementId, capi::STMT_ATTR_CB_PARAM, (const void*)&paramRowUpdateCallback);
    capi::mysql_stmt_bind_param(statementId, paramBind.data());
  }

  // Resetting C stmt handle for safe reuse. Atm the known issue is not resetting array size after bulk execution
  // failure. 
  void ServerPrepareResult::softReset()
  {
    static unsigned int resetArrSize= 0;
    capi::mysql_stmt_attr_set(statementId, capi::STMT_ATTR_ARRAY_SIZE, (const void*)&resetArrSize);
  }
}
}
