#pragma once

// 轻量 JSON 解析/序列化（移植自 CatCursor4Win，纯头文件 inline）。
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cat {
namespace dock {
namespace state {

class JsonError : public std::runtime_error {
 public:
  explicit JsonError(const std::string& what) : std::runtime_error(what) {}
};

enum class JsonType { Null, Bool, Number, String, Array, Object };

// 精简 JSON 值：足够解析帧包清单、偏好设置、适配器状态与 hook 事件。
class Json {
 public:
  Json() = default;

  static Json parse(const std::string& text);

  JsonType type() const { return type_; }
  bool isNull() const { return type_ == JsonType::Null; }
  bool isBool() const { return type_ == JsonType::Bool; }
  bool isNumber() const { return type_ == JsonType::Number; }
  bool isString() const { return type_ == JsonType::String; }
  bool isArray() const { return type_ == JsonType::Array; }
  bool isObject() const { return type_ == JsonType::Object; }

  bool asBool() const;
  double asNumber() const;
  long long asInt() const;
  const std::string& asString() const;

  size_t size() const;
  const Json& at(size_t index) const;
  const std::vector<Json>& items() const;
  const std::vector<std::pair<std::string, Json>>& members() const;

  bool has(const std::string& key) const;
  const Json* find(const std::string& key) const;
  const Json& operator[](const std::string& key) const;
  const Json& operator[](size_t index) const { return at(index); }

  // 类型化取值（缺失/类型不符时抛 JsonError，带字段名便于排查）。
  bool getBool(const std::string& key) const;
  double getNumber(const std::string& key) const;
  long long getInt(const std::string& key) const;
  const std::string& getString(const std::string& key) const;
  const Json& get(const std::string& key) const;
  const Json& getArray(const std::string& key) const;
  const Json& getObject(const std::string& key) const;

  static Json makeNull() { return Json(); }
  static Json makeBool(bool v);
  static Json makeNumber(double v);
  static Json makeString(std::string v);
  static Json makeArray();
  static Json makeObject();

  void push(Json value);
  void set(const std::string& key, Json value);
  std::string dump() const;

 private:
  JsonType type_ = JsonType::Null;
  bool bool_ = false;
  double number_ = 0;
  std::string string_;
  std::vector<Json> items_;
  std::vector<std::pair<std::string, Json>> members_;

  friend class JsonParser;
};


#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

[[noreturn]] inline void jsonFail(const std::string& msg) { throw JsonError(msg); }

inline void jsonAppendUtf8(std::string& out, unsigned cp) {
  if (cp <= 0x7F) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

class JsonParser {
 public:
  explicit JsonParser(const std::string& text) : s_(text) {}

  Json parseDocument() {
    skipWs();
    Json v = parseValue(0);
    skipWs();
    if (pos_ != s_.size()) jsonFail("JSON 末尾存在多余内容");
    return v;
  }

 private:
  const std::string& s_;
  size_t pos_ = 0;

  void skipWs() {
    while (pos_ < s_.size()) {
      char c = s_[pos_];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
      else break;
    }
  }

  char peek() const {
    if (pos_ >= s_.size()) jsonFail("JSON 意外结束");
    return s_[pos_];
  }

  bool consume(char c) {
    if (pos_ < s_.size() && s_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }

  Json parseValue(int depth) {
    if (depth > 64) jsonFail("JSON 嵌套过深");
    skipWs();
    char c = peek();
    if (c == '{') return parseObject(depth);
    if (c == '[') return parseArray(depth);
    if (c == '"') {
      Json j;
      j.type_ = JsonType::String;
      j.string_ = parseString();
      return j;
    }
    if (c == 't') return parseLiteral("true", true);
    if (c == 'f') return parseLiteral("false", false);
    if (c == 'n') return parseNull();
    if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
    jsonFail(std::string("JSON 非法字符：") + c);
  }

  Json parseLiteral(const char* lit, bool value) {
    size_t n = std::strlen(lit);
    if (s_.compare(pos_, n, lit) != 0) jsonFail("JSON 字面量无效");
    pos_ += n;
    Json j;
    j.type_ = JsonType::Bool;
    j.bool_ = value;
    return j;
  }

  Json parseNull() {
    if (s_.compare(pos_, 4, "null") != 0) jsonFail("JSON null 无效");
    pos_ += 4;
    return Json();
  }

  Json parseNumber() {
    const char* start = s_.c_str() + pos_;
    char* end = nullptr;
    double v = std::strtod(start, &end);
    if (end == start || !std::isfinite(v)) jsonFail("JSON 数字无效");
    pos_ += static_cast<size_t>(end - start);
    Json j;
    j.type_ = JsonType::Number;
    j.number_ = v;
    return j;
  }

  unsigned parseHex4() {
    if (pos_ + 4 > s_.size()) jsonFail("JSON \\u 转义不完整");
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
      char c = s_[pos_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
      else jsonFail("JSON \\u 转义含非法字符");
    }
    return v;
  }

  std::string parseString() {
    if (!consume('"')) jsonFail("JSON 字符串缺少引号");
    std::string out;
    while (pos_ < s_.size()) {
      unsigned char c = static_cast<unsigned char>(s_[pos_++]);
      if (c == '"') return out;
      if (c == '\\') {
        if (pos_ >= s_.size()) jsonFail("JSON 转义不完整");
        char e = s_[pos_++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            unsigned cp = parseHex4();
            if (cp >= 0xD800 && cp <= 0xDBFF) {
              if (pos_ + 6 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') {
                jsonFail("JSON 代理对不完整");
              }
              pos_ += 2;
              unsigned lo = parseHex4();
              if (lo < 0xDC00 || lo > 0xDFFF) jsonFail("JSON 代理对无效");
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            jsonAppendUtf8(out, cp);
            break;
          }
          default: jsonFail("JSON 未知转义字符");
        }
      } else {
        out.push_back(static_cast<char>(c));
      }
    }
    jsonFail("JSON 字符串未闭合");
  }

  Json parseArray(int depth) {
    consume('[');
    Json j;
    j.type_ = JsonType::Array;
    skipWs();
    if (consume(']')) return j;
    while (true) {
      j.items_.push_back(parseValue(depth + 1));
      skipWs();
      if (consume(']')) return j;
      if (!consume(',')) jsonFail("JSON 数组缺少逗号或 ]");
    }
  }

  Json parseObject(int depth) {
    consume('{');
    Json j;
    j.type_ = JsonType::Object;
    skipWs();
    if (consume('}')) return j;
    while (true) {
      skipWs();
      if (peek() != '"') jsonFail("JSON 对象键必须是字符串");
      std::string key = parseString();
      skipWs();
      if (!consume(':')) jsonFail("JSON 对象缺少冒号");
      Json value = parseValue(depth + 1);
      j.members_.emplace_back(std::move(key), std::move(value));
      skipWs();
      if (consume('}')) return j;
      if (!consume(',')) jsonFail("JSON 对象缺少逗号或 }");
    }
  }
};

inline Json Json::parse(const std::string& text) {
  // Windows 编辑器常写 UTF-8 BOM；解析前跳过。
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
    const std::string body = text.substr(3);
    JsonParser parser(body);
    return parser.parseDocument();
  }
  JsonParser parser(text);
  return parser.parseDocument();
}

inline bool Json::asBool() const {
  if (type_ != JsonType::Bool) throw JsonError("JSON 值不是布尔");
  return bool_;
}

inline double Json::asNumber() const {
  if (type_ != JsonType::Number) throw JsonError("JSON 值不是数字");
  return number_;
}

inline long long Json::asInt() const {
  double v = asNumber();
  if (v != std::floor(v) || v > 9.0e15 || v < -9.0e15) throw JsonError("JSON 值不是整数");
  return static_cast<long long>(v);
}

inline const std::string& Json::asString() const {
  if (type_ != JsonType::String) throw JsonError("JSON 值不是字符串");
  return string_;
}

inline size_t Json::size() const {
  if (type_ == JsonType::Array) return items_.size();
  if (type_ == JsonType::Object) return members_.size();
  throw JsonError("JSON 值没有长度");
}

inline const Json& Json::at(size_t index) const {
  if (type_ != JsonType::Array) throw JsonError("JSON 值不是数组");
  if (index >= items_.size()) throw JsonError("JSON 数组下标越界");
  return items_[index];
}

inline const std::vector<Json>& Json::items() const {
  if (type_ != JsonType::Array) throw JsonError("JSON 值不是数组");
  return items_;
}

inline const std::vector<std::pair<std::string, Json>>& Json::members() const {
  if (type_ != JsonType::Object) throw JsonError("JSON 值不是对象");
  return members_;
}

inline const Json* Json::find(const std::string& key) const {
  if (type_ != JsonType::Object) return nullptr;
  for (const auto& kv : members_) {
    if (kv.first == key) return &kv.second;
  }
  return nullptr;
}

inline bool Json::has(const std::string& key) const { return find(key) != nullptr; }

inline const Json& Json::operator[](const std::string& key) const { return get(key); }

inline const Json& Json::get(const std::string& key) const {
  const Json* v = find(key);
  if (!v) throw JsonError("JSON 缺少字段：" + key);
  return *v;
}

inline bool Json::getBool(const std::string& key) const { return get(key).asBool(); }
inline double Json::getNumber(const std::string& key) const { return get(key).asNumber(); }
inline long long Json::getInt(const std::string& key) const { return get(key).asInt(); }
inline const std::string& Json::getString(const std::string& key) const { return get(key).asString(); }

inline const Json& Json::getArray(const std::string& key) const {
  const Json& v = get(key);
  if (!v.isArray()) throw JsonError("字段 " + key + " 不是数组");
  return v;
}

inline const Json& Json::getObject(const std::string& key) const {
  const Json& v = get(key);
  if (!v.isObject()) throw JsonError("字段 " + key + " 不是对象");
  return v;
}

inline Json Json::makeBool(bool v) {
  Json j;
  j.type_ = JsonType::Bool;
  j.bool_ = v;
  return j;
}

inline Json Json::makeNumber(double v) {
  Json j;
  j.type_ = JsonType::Number;
  j.number_ = v;
  return j;
}

inline Json Json::makeString(std::string v) {
  Json j;
  j.type_ = JsonType::String;
  j.string_ = std::move(v);
  return j;
}

inline Json Json::makeArray() {
  Json j;
  j.type_ = JsonType::Array;
  return j;
}

inline Json Json::makeObject() {
  Json j;
  j.type_ = JsonType::Object;
  return j;
}

inline void Json::push(Json value) {
  if (type_ != JsonType::Array) throw JsonError("push 只能用于数组");
  items_.push_back(std::move(value));
}

inline void Json::set(const std::string& key, Json value) {
  if (type_ != JsonType::Object) throw JsonError("set 只能用于对象");
  for (auto& kv : members_) {
    if (kv.first == key) {
      kv.second = std::move(value);
      return;
    }
  }
  members_.emplace_back(key, std::move(value));
}

namespace {
void dumpString(const std::string& s, std::string& out) {
  out.push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out.push_back('"');
}

void dumpValue(const Json& j, std::string& out) {
  switch (j.type()) {
    case JsonType::Null: out += "null"; break;
    case JsonType::Bool: out += j.asBool() ? "true" : "false"; break;
    case JsonType::Number: {
      char buf[40];
      double v = j.asNumber();
      if (v == std::floor(v) && std::fabs(v) < 9.0e15) std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
      else std::snprintf(buf, sizeof(buf), "%.17g", v);
      out += buf;
      break;
    }
    case JsonType::String: dumpString(j.asString(), out); break;
    case JsonType::Array:
      out.push_back('[');
      for (size_t i = 0; i < j.size(); i++) {
        if (i) out.push_back(',');
        dumpValue(j.at(i), out);
      }
      out.push_back(']');
      break;
    case JsonType::Object: {
      out.push_back('{');
      const auto& members = j.members();
      for (size_t i = 0; i < members.size(); i++) {
        if (i) out.push_back(',');
        dumpString(members[i].first, out);
        out.push_back(':');
        dumpValue(members[i].second, out);
      }
      out.push_back('}');
      break;
    }
  }
}
}  // namespace

inline std::string Json::dump() const {
  std::string out;
  dumpValue(*this, out);
  return out;
}



} // namespace state
} // namespace dock
} // namespace cat