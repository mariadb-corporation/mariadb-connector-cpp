/************************************************************************************
   Copyright (C) 2022,2025 MariaDB Corporation AB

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


#include "mysql.h"
#include "ClientPrepareResult.h"
#include "Parameter.h"
#include "Protocol.h"


namespace mariadb
{
  const SQLString SpecChars("();><=-+,");
  const char QUOTE= '\'';
  static const char DBL_QUOTE= '"';
  static const char ZERO_BYTE= '\0';
  static const char BACKSLASH= '\\';

  void escapeData(MYSQL* conn, const char* in, std::size_t len, SQLString& out)
  {
    auto offset= out.length();
    out.resize(offset + len * 2);

    out.resize(offset + mysql_real_escape_string(conn,
      const_cast<char*>(out.data() + offset), in, static_cast<unsigned long>(len)));
  }


  ClientPrepareResult::ClientPrepareResult(
    const SQLString& _sql,
    std::vector<std::pair<std::size_t, std::size_t>>& _queryParts,
    bool _isQueryMultiValuesRewritable,
    bool _isQueryMultipleRewritable,
    bool _rewriteType,
    bool _noBackslashEscapes)
    : sql(_sql)
    , queryParts(_queryParts)
    , isQueryMultiValuesRewritableFlag(_isQueryMultiValuesRewritable)
    , isQueryMultipleRewritableFlag(_isQueryMultipleRewritable)
    , paramCount(static_cast<uint32_t>(queryParts.size()) - (_rewriteType ? 3 : 1))
    , rewriteType(_rewriteType)
    , noBackslashEscapes(_noBackslashEscapes)
  {
  }


  /**
    * Valid that query is valid (no ending semi colon, or end-of line comment ).
    *
    * @param queryString query
    * @param noBackslashEscapes escape
    * @return valid flag
    */
  bool ClientPrepareResult::canAggregateSemiColon(const SQLString& queryString, bool noBackslashEscapes)
  {
    LexState state= LexState::Normal;
    char lastChar= '\0';

    bool singleQuotes= false;
    bool endingSemicolon= false;

    for (char car : queryString) {

      if (state == LexState::Escape
        &&!((car == '\''&&singleQuotes)||(car == '"'&&!singleQuotes))) {
        state= LexState::SqlString;
        lastChar= car;
        continue;
      }

      switch (car) {
      case '*':
        if (state == LexState::Normal &&lastChar == '/') {
          state= LexState::SlashStarComment;
          car= '\0'; // "/*/" is not the complete comment - this '*' can't be the end of it
        }
        break;

      case '/':
        if (state == LexState::SlashStarComment &&lastChar == '*') {
          state= LexState::Normal;
        }
        break;

      case '#':
        if (state == LexState::Normal) {
          state= LexState::EOLComment;
        }
        break;

      case '-':
        if (state == LexState::Normal &&lastChar == '-') {
          state= LexState::EOLComment;
        }
        break;
      case ';':
        if (state == LexState::Normal) {
          endingSemicolon= true;
        }
        break;
      case '\n':
        if (state == LexState::EOLComment) {
          state= LexState::Normal;
        }
        break;
      case '"':
        if (state == LexState::Normal) {
          state= LexState::SqlString;
          singleQuotes= false;
        }
        else if (state == LexState::SqlString &&!singleQuotes) {
          state= LexState::Normal;
        }
        else if (state == LexState::Escape &&!singleQuotes) {
          state= LexState::SqlString;
        }
        break;

      case '\'':
        if (state == LexState::Normal) {
          state= LexState::SqlString;
          singleQuotes= true;
        }
        else if (state == LexState::SqlString &&singleQuotes) {
          state= LexState::Normal;
        }
        else if (state == LexState::Escape &&singleQuotes) {
          state= LexState::SqlString;
        }
        break;

      case '\\':
        if (noBackslashEscapes) {
          break;
        }
        if (state == LexState::SqlString) {
          state= LexState::Escape;
        }
        break;
      case '`':
        if (state == LexState::Backtick) {
          state= LexState::Normal;
        }
        else if (state == LexState::Normal) {
          state= LexState::Backtick;
        }
        break;
      default:

        if (state == LexState::Normal && endingSemicolon && ((int8_t)car >=40)) {
          endingSemicolon= false;
        }
        break;
      }
      lastChar= car;
    }
    return state != LexState::EOLComment && !endingSemicolon;
  }


  typedef std::pair<std::size_t, std::size_t> QueryPart;

  struct ParserTables
  {
    bool rewritable[256];
    bool rewritableWatch[256];

    ParserTables()
    {
      for (std::size_t i= 0; i < 256; ++i) {
        rewritable[i]= false;
        rewritableWatch[i]= (i >= 40 && i < 128 && i != '\\' && i != '/');
      }
      for (const char* c= "*#-\"';?`sSvVlL()"; *c != '\0'; ++c) {
        rewritable[static_cast<unsigned char>(*c)]= rewritableWatch[static_cast<unsigned char>(*c)]= true;
      }
    }
  };

  static const ParserTables parserTables;

  static inline std::size_t skipQuoted(const char* query, std::size_t queryLength, std::size_t i, char quote, bool backslashEscapes)
  {
    ++i;
    if (backslashEscapes) {
      while (i < queryLength && query[i] != quote) {
        if (query[i] == '\\') {
          ++i;
        }
        ++i;
      }
    }
    else {
      while (i < queryLength && query[i] != quote) {
        ++i;
      }
    }
    return i;
  }

  static inline std::size_t skipLine(const char* query, std::size_t queryLength, std::size_t i)
  {
    while (i < queryLength && query[i] != '\n') {
      ++i;
    }
    return i;
  }

  static inline bool isDashComment(const char* query, std::size_t queryLength, std::size_t i, std::size_t lookBehindFrom)
  {
    return i >= lookBehindFrom && query[i - 1] == '-' &&
      (i + 1 >= queryLength || static_cast<unsigned char>(query[i + 1]) <= ' ');
  }

  static inline std::size_t skipBlockComment(const char* query, std::size_t queryLength, std::size_t i)
  {
    i+= 2;
    while (i < queryLength && !(query[i] == '/' && query[i - 1] == '*')) {
      ++i;
    }
    return i;
  }

  static inline bool isKeyword(const char* query, const char* lcKeyword, std::size_t len)
  {
    for (std::size_t i= 0; i < len; ++i) {
      if ((query[i] | 0x20) != lcKeyword[i]) {
        return false;
      }
    }
    return true;
  }

  /**
    * Separate query in a String list and set flag isQueryMultiValuesRewritable The parameters "?"
    * (not in comments) emplacements are to be known.
    *
    * <p>The only rewritten queries follow these notation: INSERT [LOW_PRIORITY | DELAYED |
    * HIGH_PRIORITY] [IGNORE] [INTO] tbl_name [PARTITION (partition_list)] [(col,...)] {VALUES |
    * VALUE} (...) [ ON DUPLICATE KEY UPDATE col=expr [, col=expr] ... ] With expr without parameter.
    *
    * <p>Query with LAST_INSERT_ID() will not be rewritten
    *
    * <p>INSERT ... SELECT will not be rewritten.
    *
    * <p>String list :
    *
    * <ul>
    *   <li>pre value part
    *   <li>After value and first parameter part
    *   <li>for each parameters :
    *       <ul>
    *         <li>part after parameter and before last parenthesis
    *         <li>Last query part
    *       </ul>
    * </ul>
    *
    * <p>example : INSERT INTO TABLE(col1,col2,col3,col4, col5) VALUES (9, ?, 5, ?, 8) ON DUPLICATE
    * KEY UPDATE col2=col2+10
    *
    * <ul>
    *   <li>pre value part : INSERT INTO TABLE(col1,col2,col3,col4, col5) VALUES
    *   <li>after value part : "(9 "
    *   <li>part after parameter 1: ", 5," - ", 5," - ",8)"
    *   <li>last part : ON DUPLICATE KEY UPDATE col2=col2+10
    * </ul>
    *
    * <p>With 2 series of parameters, this query will be rewritten like [INSERT INTO
    * TABLE(col1,col2,col3,col4, col5) VALUES][ (9, param0_1, 5, param0_2, 8)][, (9, param1_1, 5,
    * param1_2, 8)][ ON DUPLICATE KEY UPDATE col2=col2+10]
    *
    * @param queryString query String
    * @param noBackslashEscapes must backslash be escaped.
    * @return List of query part.
    */
  ClientPrepareResult* ClientPrepareResult::rewritableParts(const SQLString& queryString, bool noBackslashEscapes)
  {
    const char* query= queryString.c_str();
    std::size_t queryLength= queryString.length();
    bool reWritablePrepare= true;
    bool multipleQueriesPrepare= true;
    std::vector<QueryPart> partList(2, QueryPart(0, 0));
    QueryPart preValuePart1(0, 0), preValuePart2(0, 0), postValuePart(0, 0);
    bool preValuePart1Set= false, preValuePart2Set= false, postValuePartSet= false;

    int32_t isInParenthesis= 0;
    bool isFirstChar= true;
    bool isInsert= false;
    bool valuesFound= false;
    bool semicolon= false;
    bool hasParam= false;
    std::size_t partBegin= 0;
    std::size_t lookBehindFrom= 1;
    const bool* special= parserTables.rewritableWatch;
    std::size_t i= 0;

    partList.reserve(std::max(std::size_t(10), queryLength / 64)); // TODO: consts with some meaningful names in appropriate place

    for (;;) {
      while (i < queryLength && !special[static_cast<unsigned char>(query[i])]) {
        ++i;
      }
      if (i >= queryLength) {
        break;
      }
      char car= query[i];

      switch (car) {
      case '?':
        hasParam= true;
        if (!preValuePart1Set) {
          preValuePart1= QueryPart(partBegin, i - partBegin);
          preValuePart1Set= true;
          partBegin= i;
        }
        if (!preValuePart2Set) {
          preValuePart2= QueryPart(partBegin, i - partBegin);
          preValuePart2Set= true;
        }
        else {
          if (postValuePartSet) {
            reWritablePrepare= false;
            partBegin= postValuePart.first;
            postValuePart= QueryPart(0, 0);
            postValuePartSet= false;
          }
          partList.emplace_back(partBegin, i - partBegin);
        }
        partBegin= i + 1;
        break;

      case '\'':
      case '"':
        i= skipQuoted(query, queryLength, i, car, !noBackslashEscapes);
        break;

      case '`':
        i= skipQuoted(query, queryLength, i, car, false);
        break;

      case '*':
        if (i >= lookBehindFrom && query[i - 1] == '/') {
          i= skipBlockComment(query, queryLength, i);
          lookBehindFrom= i + 2;
        }
        break;

      case '-':
        if (isDashComment(query, queryLength, i, lookBehindFrom)) {
          multipleQueriesPrepare= false;
          if (semicolon) {
            special= parserTables.rewritableWatch;
          }
          i= skipLine(query, queryLength, i + 1);
        }
        break;

      case '#':
        i= skipLine(query, queryLength, i + 1);
        break;

      case ';':
        semicolon= true;
        multipleQueriesPrepare= false;
        special= parserTables.rewritableWatch;
        break;

      case 's':
      case 'S':
        if (!postValuePartSet
          && queryLength > i + 7
          && isKeyword(query + i + 1, "elect", 5)) {

          if (i > 0 && (static_cast<unsigned char>(query[i - 1]) > ' ' && SpecChars.find_first_of(query[i - 1]) == std::string::npos)) {
            break;
          }
          if (static_cast<unsigned char>(query[i + 6]) > ' ' && SpecChars.find_first_of(query[i + 6]) == std::string::npos) {
            break;
          }
          reWritablePrepare= false;
        }
        break;

      case 'v':
      case 'V':
        if (!preValuePart1Set
          && (i == 0 || query[i - 1] == ')' || (static_cast<unsigned char>(query[i - 1]) <= 40))
          && queryLength > i + 7
          && isKeyword(query + i + 1, "alues", 5)
          && (query[i + 6] == '(' || (static_cast<unsigned char>(query[i + 6]) <= 40))) {
          i+= 5;
          preValuePart1= QueryPart(partBegin, i + 1 - partBegin);
          preValuePart1Set= true;
          valuesFound= true;
          partBegin= i + 1;
        }
        break;

      case 'l':
      case 'L':
        if (queryLength > i + 14
          && isKeyword(query + i + 1, "ast", 3)
          && query[i + 4] == '_'
          && isKeyword(query + i + 5, "insert", 6)
          && query[i + 11] == '_'
          && isKeyword(query + i + 12, "id", 2)
          && query[i + 14] == '(') {
          reWritablePrepare= false;
        }
        break;

      case '(':
        ++isInParenthesis;
        break;

      case ')':
        --isInParenthesis;
        if (isInParenthesis == 0 && preValuePart2Set && !postValuePartSet) {
          postValuePart= QueryPart(partBegin, i + 1 - partBegin);
          postValuePartSet= true;
          partBegin= i + 1;
        }
        break;

      default:
        if (isFirstChar) {
          isInsert= (car == 'I' || car == 'i');
          isFirstChar= false;
        }
        if (semicolon) {
          reWritablePrepare= false;
          multipleQueriesPrepare= true;
        }
        special= parserTables.rewritable;
        break;
      }
      ++i;
    }

    if (!hasParam) {
      if (!preValuePart1Set) {
        partList[1]= QueryPart(0, queryLength);
      }
      else {
        partList[0]= QueryPart(partBegin, queryLength - partBegin);
        partList[1]= preValuePart1;
      }
      partList.emplace_back(queryLength, 0);
    }
    else {
      partList[0]= preValuePart2;
      partList[1]= preValuePart1;
      partList.push_back(postValuePartSet ? postValuePart : QueryPart(partBegin, 0));
      partList.emplace_back(partBegin, queryLength - partBegin);
    }

    if (!isInsert || !valuesFound) {
      reWritablePrepare= false;
    }

    return new ClientPrepareResult(
      queryString, partList, reWritablePrepare, multipleQueriesPrepare, true, noBackslashEscapes);
  }

  const SQLString& ClientPrepareResult::getSql() const
  {
    return sql;
  }


  const std::vector<std::pair<std::size_t, std::size_t>>& ClientPrepareResult::getQueryParts() const
  {
    return queryParts;
  }


  bool ClientPrepareResult::isQueryMultiValuesRewritable() const
  {
    return isQueryMultiValuesRewritableFlag;
  }

  bool ClientPrepareResult::isQueryMultipleRewritable() const
  {
    return isQueryMultipleRewritableFlag;
  }

  bool ClientPrepareResult::isRewriteType() const
  {
    return rewriteType;
  }

  std::size_t ClientPrepareResult::getParamCount() const
  {
    return paramCount;
  }


  std::size_t estimatePreparedQuerySize(const ClientPrepareResult* clientPrepareResult, const std::vector<std::pair<std::size_t, std::size_t>>& queryPart,
    MYSQL_BIND* parameters)
  {
    std::size_t estimate= queryPart.front().second + 1/* for \0 */, offset= 0;
    if (clientPrepareResult->isRewriteType()) {
      estimate += queryPart[1].second + queryPart[clientPrepareResult->getParamCount() + 2].second;
      offset= 1;
    }
    for (uint32_t i= 0; i < clientPrepareResult->getParamCount(); ++i) {
      estimate += (parameters)[i].buffer_length*2 + 2; // The string needs to be escaped - all characters in the worst case,
                                                       // + 2 quotes
      estimate += queryPart[i + 1 + offset].second;
    }
    estimate= ((estimate + 7) / 8) * 8;
    return estimate;
  }


  void assemblePreparedQueryForExec(
    SQLString& out,
    const ClientPrepareResult* clientPrepareResult,
    MYSQL_BIND* parameters,
    std::map<uint32_t,std::string>& longData,
    MYSQL* conn)
  {
    const std::vector<std::pair<std::size_t, std::size_t>>& queryPart= clientPrepareResult->getQueryParts();
    const SQLString &query= clientPrepareResult->getSql();
    const auto paramCount= clientPrepareResult->getParamCount();

    for (auto pair : longData) {
      if (parameters[pair.first].buffer == nullptr) {
        parameters[pair.first].buffer= const_cast<void*>(static_cast<const void*>(pair.second.data()));
        parameters[pair.first].buffer_length= static_cast<unsigned long>(pair.second.length());
        parameters[pair.first].buffer_type= MYSQL_TYPE_BLOB;
      }
    }
    std::size_t estimate= estimatePreparedQuerySize(clientPrepareResult, queryPart, parameters);

    if (estimate > out.capacity() - out.length()) {
      out.reserve(out.length() + estimate);
    }
    if (clientPrepareResult->isRewriteType()) {

      out.append(query.c_str() + queryPart[1].first, queryPart[1].second);
      out.append(query.c_str() + queryPart[0].first, queryPart[0].second);

      for (uint32_t i= 0; i < clientPrepareResult->getParamCount(); i++) {
        Parameter::toString(conn, out, parameters[i]);
        out.append(query.c_str() + queryPart[i + 2].first, queryPart[i + 2].second);
      }
      out.append(query.c_str() + queryPart[paramCount + 2].first, queryPart[paramCount + 2].second);
    }
    else {
      out.append(query.c_str() + queryPart.front().first, queryPart.front().second);
      for (uint32_t i= 0; i < clientPrepareResult->getParamCount(); i++) {
        Parameter::toString(conn, out, parameters[i]);
        out.append(query.c_str() + queryPart[i + 1].first, queryPart[i + 2].second);
      }
    }
  }


  SQLString& ClientPrepareResult::assembleQuery(SQLString& sql, MYSQL_BIND* parameters, std::map<uint32_t,
    std::string> &longData, MYSQL* conn) const
  {
    if (getParamCount() == 0) {
      return sql.append(this->sql);
    }
    assemblePreparedQueryForExec(sql, this, parameters, longData, conn);
    return sql;
  }


  bool skipParamRow(MYSQL_BIND* param, std::size_t paramCount, std::size_t row)
  {
    for (std::size_t col= 0; col < paramCount; ++col) {
      if (param[col].u.indicator != nullptr && param[col].u.indicator[row] == STMT_INDICATOR_IGNORE_ROW) {
        return true;
      }
    }
    return false;
  }

  /* Constructs using parameter arrays INSERT with multiple VALUES sets(i.e. VALUES(...),(...),...) */
  std::size_t assembleMultiValuesQuery(SQLString& pos, const ClientPrepareResult* clientPrepareResult,
    MYSQL_BIND* parameters, uint32_t arraySize, std::size_t currentIndex, MYSQL* conn)
  {
    std::size_t index= currentIndex, capacity= pos.capacity(), estimatedLength= 0;
    const std::vector<std::pair<std::size_t, std::size_t>> &queryParts= clientPrepareResult->getQueryParts();
    const std::size_t paramCount= clientPrepareResult->getParamCount();
    const char *query= clientPrepareResult->getSql().c_str();

    pos.append(query + queryParts[1].first, queryParts[1].second); // firstPart
    pos.append(query + queryParts.front().first, queryParts.front().second); // secondPart)
    size_t lastPartLength= queryParts[paramCount + 2].second;
    size_t intermediatePartLength= queryParts[1].second;

    while (skipParamRow(parameters, paramCount, index)) { ++index; }
    estimatedLength= pos.length();
    for (size_t i= 0; i < paramCount; ++i) {
      Parameter::toString(conn, pos, parameters[i], index);
      pos.append(query + queryParts[i + 2].first, queryParts[i + 2].second);
      intermediatePartLength+= queryParts[i + 2].second;
    }
    ++index;
    // Now we have one paramset length in estimatedLength, that we can take for estimation
    estimatedLength= pos.length() + (pos.length() - estimatedLength)*(arraySize - index);
    if (estimatedLength > capacity) {
      pos.reserve(((std::min(Protocol::MAX_PACKET_LENGTH, static_cast<int64_t>((estimatedLength)) + 7) / 8) * 8));
    }

    while (index < arraySize) {

      if (skipParamRow(parameters, paramCount, index)) {
        ++index;
        continue;
      }
      int64_t parameterLength= 0;
      bool knownParameterSize= true;
      for (size_t i= 0; i < paramCount; ++i) {
        int64_t paramSize= Parameter::getApproximateStringLength(parameters[i], index);
        if (paramSize == -1) {
          knownParameterSize= false;
          break;
        }
        parameterLength+= paramSize;
      }

      if (knownParameterSize) {

        if (Protocol::checkRemainingSize(pos.length() + 1 + parameterLength + intermediatePartLength + lastPartLength)) {
          pos.append(1, ',');
          pos.append(query + queryParts.front().first, queryParts.front().second);

          for (size_t i= 0; i < paramCount; i++) {
            Parameter::toString(conn, pos, parameters[i], index);
            pos.append(query + queryParts[i + 2].first, queryParts[i + 2].second);
          }
          ++index;
        }
        else {
          break;
        }
      }
      else {
        pos.append(1, ',');
        pos.append(query + queryParts.front().first, queryParts.front().second);

        for (size_t i= 0; i < paramCount; i++) {
          Parameter::toString(conn, pos, parameters[i], index);
          pos.append(query + queryParts[i + 2].first, queryParts[i + 2].second);
        }
        ++index;
        break;
      }
    }
    pos.append(query + queryParts[paramCount + 2].first, queryParts[paramCount + 2].second);
    return index;
  }

  /* Assembles query batch using parameter arrays */
  std::size_t assembleBatchRewriteQuery(SQLString& pos, const ClientPrepareResult* clientPrepareResult,
    MYSQL_BIND* parameters, uint32_t arraySize, std::size_t currentIndex, MYSQL* conn)
  {
    std::size_t index= currentIndex, capacity= pos.capacity(), estimatedLength;
    const std::vector<std::pair<size_t, size_t>> queryParts= clientPrepareResult->getQueryParts();
    const SQLString &query= clientPrepareResult->getSql();
    const std::size_t paramCount= clientPrepareResult->getParamCount();
    const auto& firstPart= queryParts[1];
    const auto& secondPart= queryParts.front();

    pos.append(query, firstPart.first, firstPart.second);
    pos.append(query, secondPart.first, secondPart.second);

    std::size_t staticLength= 1;
    for (auto& queryPart : queryParts) {
      staticLength += queryPart.second;
    }

    for (size_t i= 0; i < paramCount; ++i) {
      Parameter::toString(conn, pos, parameters[i], index);
      pos.append(query, queryParts[i + 2].first, queryParts[i + 2].second);
    }
    pos.append(query, queryParts[paramCount + 2].first, queryParts[paramCount + 2].second);
    ++index;
    estimatedLength= pos.length() * (arraySize - currentIndex);
    if (estimatedLength > capacity) {
      pos.reserve(((std::min<std::size_t>(Protocol::MAX_PACKET_LENGTH, estimatedLength) + 7) / 8) * 8);
    }

    while (index < arraySize) {
      int64_t parameterLength= 0;
      bool knownParameterSize= true;

      for (std::size_t i= 0; i < paramCount; ++i) {
        int64_t paramSize= Parameter::getApproximateStringLength(parameters[i], index);
        if (paramSize == -1) {
          knownParameterSize= false;
          break;
        }
        parameterLength += paramSize;
      }

      if (knownParameterSize) {

        if (Protocol::checkRemainingSize(pos.length() + staticLength + parameterLength)) {
          pos.append(1, ';');
          pos.append(query, firstPart.first, firstPart.second);
          pos.append(query, secondPart.first, secondPart.second);
          for (size_t i= 0; i < paramCount; i++) {
            Parameter::toString(conn, pos, parameters[i], index);
            pos.append(query, queryParts[i + 2].first, queryParts[i + 2].second);
          }
          pos.append(query, queryParts[paramCount + 2].first, queryParts[paramCount + 2].second);
          ++index;
        }
        else {
          break;
        }
      }
      else {

        pos.append(1, ';');
        pos.append(query, firstPart.first, firstPart.second);
        pos.append(query, secondPart.first, secondPart.second);
        for (size_t i= 0; i < paramCount; i++) {
          Parameter::toString(conn, pos, parameters[i], index);
          pos.append(query, queryParts[i + 2].first, queryParts[i + 2].second);
        }
        pos.append(query, queryParts[paramCount + 2].first, queryParts[paramCount + 2].second);
        ++index;
        break;
      }
    }
    return index;
  }


  std::size_t ClientPrepareResult::assembleBatchQuery(SQLString& sql, MYSQL_BIND* parameters, uint32_t arraySize,
    std::size_t nextIndex, MYSQL* conn) const
  {
    sql.reserve(2048);
    if (isQueryMultiValuesRewritable()) {
      // values rewritten in one query :
      // INSERT INTO X(a,b) VALUES (1,2), (3,4), ...
      nextIndex= assembleMultiValuesQuery(sql, this, parameters, arraySize, nextIndex, conn);
    }
    else if (isQueryMultipleRewritable()) {
      nextIndex= assembleBatchRewriteQuery(sql, this, parameters, arraySize, nextIndex, conn);
    }
    return nextIndex;
  }
} // namespace mariadb
