// 最小 JSON 實作:解析、序列化、存取。物件保留插入順序。
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mohny::json {

class Error : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class Value {
 public:
  enum class Type { Null, Bool, Number, String, Array, Object };
  using Array = std::vector<Value>;
  using Member = std::pair<std::string, Value>;
  using Object = std::vector<Member>;

  Value() = default;
  Value(std::nullptr_t) {}
  Value(bool b) : type_(Type::Bool), bool_(b) {}
  Value(int v) : type_(Type::Number), num_(v) {}
  Value(long v) : type_(Type::Number), num_(static_cast<double>(v)) {}
  Value(long long v) : type_(Type::Number), num_(static_cast<double>(v)) {}
  Value(unsigned v) : type_(Type::Number), num_(v) {}
  Value(unsigned long v) : type_(Type::Number), num_(static_cast<double>(v)) {}
  Value(unsigned long long v) : type_(Type::Number), num_(static_cast<double>(v)) {}
  Value(double v) : type_(Type::Number), num_(v) {}
  Value(const char* s) : type_(Type::String), str_(s) {}
  Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
  Value(Array a) : type_(Type::Array), arr_(std::move(a)) {}

  static Value object() {
    Value v;
    v.type_ = Type::Object;
    return v;
  }
  static Value array() {
    Value v;
    v.type_ = Type::Array;
    return v;
  }

  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::Null; }
  bool is_bool() const { return type_ == Type::Bool; }
  bool is_number() const { return type_ == Type::Number; }
  bool is_string() const { return type_ == Type::String; }
  bool is_array() const { return type_ == Type::Array; }
  bool is_object() const { return type_ == Type::Object; }

  bool as_bool() const;
  double as_number() const;
  int as_int() const;
  std::uint64_t as_u64() const;
  const std::string& as_string() const;
  const Array& as_array() const;
  Array& as_array();
  const Object& as_object() const;
  Object& as_object();

  // 物件存取
  const Value* find(const std::string& key) const;
  bool contains(const std::string& key) const { return find(key) != nullptr; }
  const Value& at(const std::string& key) const;  // 不存在時丟出 Error
  Value& operator[](const std::string& key);       // 不存在時插入 null
  double get_number(const std::string& key, double def) const;
  int get_int(const std::string& key, int def) const;
  bool get_bool(const std::string& key, bool def) const;
  std::string get_string(const std::string& key, const std::string& def) const;

  // 陣列存取
  const Value& at(std::size_t i) const;
  std::size_t size() const;
  void push_back(Value v);

  static Value parse(const std::string& text);
  std::string dump(int indent = -1) const;

 private:
  void dump_to(std::string& out, int indent, int depth) const;

  Type type_ = Type::Null;
  bool bool_ = false;
  double num_ = 0.0;
  std::string str_;
  Array arr_;
  Object obj_;
};

std::string type_name(Value::Type t);

}  // namespace mohny::json
