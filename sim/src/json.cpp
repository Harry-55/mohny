#include "mohny/json.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>

namespace mohny::json {

std::string type_name(Value::Type t) {
  switch (t) {
    case Value::Type::Null: return "null";
    case Value::Type::Bool: return "bool";
    case Value::Type::Number: return "number";
    case Value::Type::String: return "string";
    case Value::Type::Array: return "array";
    case Value::Type::Object: return "object";
  }
  return "?";
}

namespace {
[[noreturn]] void type_error(Value::Type want, Value::Type got) {
  throw Error("JSON 型別錯誤:需要 " + type_name(want) + ",實際為 " + type_name(got));
}
}  // namespace

bool Value::as_bool() const {
  if (type_ != Type::Bool) type_error(Type::Bool, type_);
  return bool_;
}
double Value::as_number() const {
  if (type_ != Type::Number) type_error(Type::Number, type_);
  return num_;
}
int Value::as_int() const {
  double d = as_number();
  if (d != std::floor(d)) throw Error("JSON 需要整數,實際為 " + std::to_string(d));
  return static_cast<int>(d);
}
std::uint64_t Value::as_u64() const {
  // 大整數以字串傳遞以免精度遺失
  if (type_ == Type::String) return std::stoull(str_);
  double d = as_number();
  if (d < 0) throw Error("JSON 需要非負整數");
  return static_cast<std::uint64_t>(d);
}
const std::string& Value::as_string() const {
  if (type_ != Type::String) type_error(Type::String, type_);
  return str_;
}
const Value::Array& Value::as_array() const {
  if (type_ != Type::Array) type_error(Type::Array, type_);
  return arr_;
}
Value::Array& Value::as_array() {
  if (type_ != Type::Array) type_error(Type::Array, type_);
  return arr_;
}
const Value::Object& Value::as_object() const {
  if (type_ != Type::Object) type_error(Type::Object, type_);
  return obj_;
}
Value::Object& Value::as_object() {
  if (type_ != Type::Object) type_error(Type::Object, type_);
  return obj_;
}

const Value* Value::find(const std::string& key) const {
  if (type_ != Type::Object) return nullptr;
  for (const auto& [k, v] : obj_)
    if (k == key) return &v;
  return nullptr;
}
const Value& Value::at(const std::string& key) const {
  const Value* v = find(key);
  if (!v) throw Error("JSON 缺少欄位 \"" + key + "\"");
  return *v;
}
Value& Value::operator[](const std::string& key) {
  if (type_ == Type::Null) type_ = Type::Object;
  if (type_ != Type::Object) type_error(Type::Object, type_);
  for (auto& [k, v] : obj_)
    if (k == key) return v;
  obj_.emplace_back(key, Value());
  return obj_.back().second;
}
double Value::get_number(const std::string& key, double def) const {
  const Value* v = find(key);
  return v && !v->is_null() ? v->as_number() : def;
}
int Value::get_int(const std::string& key, int def) const {
  const Value* v = find(key);
  return v && !v->is_null() ? v->as_int() : def;
}
bool Value::get_bool(const std::string& key, bool def) const {
  const Value* v = find(key);
  return v && !v->is_null() ? v->as_bool() : def;
}
std::string Value::get_string(const std::string& key, const std::string& def) const {
  const Value* v = find(key);
  return v && !v->is_null() ? v->as_string() : def;
}

const Value& Value::at(std::size_t i) const {
  const auto& a = as_array();
  if (i >= a.size()) throw Error("JSON 陣列索引超出範圍");
  return a[i];
}
std::size_t Value::size() const {
  if (type_ == Type::Array) return arr_.size();
  if (type_ == Type::Object) return obj_.size();
  return 0;
}
void Value::push_back(Value v) {
  if (type_ == Type::Null) type_ = Type::Array;
  as_array().push_back(std::move(v));
}

// ---------------------------------------------------------------- 解析

namespace {

class Parser {
 public:
  explicit Parser(const std::string& s) : s_(s) {}

  Value parse_document() {
    Value v = parse_value(0);
    skip_ws();
    if (pos_ != s_.size()) fail("文件結尾有多餘字元");
    return v;
  }

 private:
  [[noreturn]] void fail(const std::string& msg) const {
    throw Error("JSON 解析錯誤(位置 " + std::to_string(pos_) + "):" + msg);
  }
  void skip_ws() {
    while (pos_ < s_.size() &&
           (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r'))
      ++pos_;
  }
  char peek() {
    skip_ws();
    if (pos_ >= s_.size()) fail("非預期的結尾");
    return s_[pos_];
  }
  void expect_literal(const char* lit) {
    std::size_t n = std::char_traits<char>::length(lit);
    if (s_.compare(pos_, n, lit) != 0) fail(std::string("預期 ") + lit);
    pos_ += n;
  }

  Value parse_value(int depth) {
    if (depth > 256) fail("巢狀層數過深");
    char c = peek();
    switch (c) {
      case '{': return parse_object(depth);
      case '[': return parse_array(depth);
      case '"': return Value(parse_string());
      case 't': expect_literal("true"); return Value(true);
      case 'f': expect_literal("false"); return Value(false);
      case 'n': expect_literal("null"); return Value();
      default:
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        fail(std::string("非預期字元 '") + c + "'");
    }
  }

  Value parse_object(int depth) {
    ++pos_;  // {
    Value obj = Value::object();
    if (peek() == '}') {
      ++pos_;
      return obj;
    }
    while (true) {
      if (peek() != '"') fail("物件鍵必須是字串");
      std::string key = parse_string();
      if (peek() != ':') fail("預期 ':'");
      ++pos_;
      obj[key] = parse_value(depth + 1);
      char c = peek();
      ++pos_;
      if (c == '}') return obj;
      if (c != ',') fail("預期 ',' 或 '}'");
    }
  }

  Value parse_array(int depth) {
    ++pos_;  // [
    Value arr = Value::array();
    if (peek() == ']') {
      ++pos_;
      return arr;
    }
    while (true) {
      arr.push_back(parse_value(depth + 1));
      char c = peek();
      ++pos_;
      if (c == ']') return arr;
      if (c != ',') fail("預期 ',' 或 ']'");
    }
  }

  static void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  std::uint32_t parse_hex4() {
    if (pos_ + 4 > s_.size()) fail("\\u 跳脫不完整");
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      char c = s_[pos_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else fail("\\u 跳脫含非十六進位字元");
    }
    return v;
  }

  std::string parse_string() {
    ++pos_;  // "
    std::string out;
    while (true) {
      if (pos_ >= s_.size()) fail("字串未結束");
      char c = s_[pos_++];
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) fail("字串含控制字元");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos_ >= s_.size()) fail("跳脫不完整");
      char e = s_[pos_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          std::uint32_t cp = parse_hex4();
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
              pos_ += 2;
              std::uint32_t lo = parse_hex4();
              if (lo < 0xDC00 || lo > 0xDFFF) fail("無效的 UTF-16 代理對");
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            } else {
              fail("孤立的 UTF-16 高代理");
            }
          }
          append_utf8(out, cp);
          break;
        }
        default: fail(std::string("未知跳脫 \\") + e);
      }
    }
  }

  Value parse_number() {
    std::size_t start = pos_;
    if (s_[pos_] == '-') ++pos_;
    while (pos_ < s_.size() && std::string_view("0123456789+-.eE").find(s_[pos_]) != std::string_view::npos)
      ++pos_;
    double d = 0;
    auto [ptr, ec] = std::from_chars(s_.data() + start, s_.data() + pos_, d);
    if (ec != std::errc() || ptr != s_.data() + pos_) fail("無效數字");
    return Value(d);
  }

  const std::string& s_;
  std::size_t pos_ = 0;
};

void dump_string(std::string& out, const std::string& s) {
  out += '"';
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned char>(c));
          out += buf;
        } else {
          out += c;
        }
    }
  }
  out += '"';
}

void dump_number(std::string& out, double d) {
  if (!std::isfinite(d)) {
    out += "null";
    return;
  }
  if (d == std::floor(d) && std::fabs(d) < 1e15) {
    out += std::to_string(static_cast<long long>(d));
    return;
  }
  char buf[64];
  auto [ptr, ec] = std::to_chars(buf, buf + sizeof buf, d);
  out.append(buf, ptr);
}

void newline(std::string& out, int indent, int depth) {
  if (indent < 0) return;
  out += '\n';
  out.append(static_cast<std::size_t>(indent * depth), ' ');
}

}  // namespace

Value Value::parse(const std::string& text) { return Parser(text).parse_document(); }

std::string Value::dump(int indent) const {
  std::string out;
  dump_to(out, indent, 0);
  return out;
}

void Value::dump_to(std::string& out, int indent, int depth) const {
  switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number: dump_number(out, num_); break;
    case Type::String: dump_string(out, str_); break;
    case Type::Array: {
      if (arr_.empty()) {
        out += "[]";
        break;
      }
      // 純數字陣列不換行,讓輸出精簡
      bool flat = true;
      for (const auto& v : arr_)
        if (v.is_array() || v.is_object()) flat = false;
      out += '[';
      for (std::size_t i = 0; i < arr_.size(); ++i) {
        if (i) out += indent >= 0 && flat ? ", " : ",";
        if (!flat) newline(out, indent, depth + 1);
        arr_[i].dump_to(out, indent, depth + 1);
      }
      if (!flat) newline(out, indent, depth);
      out += ']';
      break;
    }
    case Type::Object: {
      if (obj_.empty()) {
        out += "{}";
        break;
      }
      out += '{';
      for (std::size_t i = 0; i < obj_.size(); ++i) {
        if (i) out += ',';
        newline(out, indent, depth + 1);
        dump_string(out, obj_[i].first);
        out += indent >= 0 ? ": " : ":";
        obj_[i].second.dump_to(out, indent, depth + 1);
      }
      newline(out, indent, depth);
      out += '}';
      break;
    }
  }
}

}  // namespace mohny::json
