#include "retiretier/json_text.hpp"

#include "retiretier/crypto.hpp"

#include <cstring>

namespace retiretier {

using nlohmann::json;

namespace {

bool is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Where things are in the text. Offsets are into JsonText::text_.
struct Element {
  std::size_t start = 0;        // the key's opening quote, or the value's start in an array
  std::size_t value_start = 0;
  std::size_t value_end = 0;    // one past the value
  std::string key;              // objects only
};

struct Container {
  std::size_t open = 0;   // '{' or '['
  std::size_t close = 0;  // '}' or ']'
  bool object = false;
  std::vector<Element> elements;
};

class Scanner {
 public:
  explicit Scanner(const std::string& t) : t_(t) {}

  std::size_t skip_ws(std::size_t p) const {
    while (p < t_.size() && is_ws(t_[p])) ++p;
    return p;
  }

  // One past the value starting at p (p at its first character).
  std::size_t value_end(std::size_t p) const {
    if (p >= t_.size()) throw JsonTextError("unexpected end of JSON");
    const char c = t_[p];
    if (c == '"') return string_end(p);
    if (c == '{' || c == '[') return container(p).close + 1;
    // Number or literal: up to the next delimiter.
    while (p < t_.size() && !is_ws(t_[p]) && !std::strchr(",:]}", t_[p])) ++p;
    return p;
  }

  std::size_t string_end(std::size_t p) const {
    ++p;
    while (p < t_.size()) {
      if (t_[p] == '\\') {
        p += 2;
      } else if (t_[p] == '"') {
        return p + 1;
      } else {
        ++p;
      }
    }
    throw JsonTextError("unterminated string");
  }

  Container container(std::size_t p) const {
    Container c;
    c.open = p;
    c.object = t_[p] == '{';
    const char close = c.object ? '}' : ']';
    p = skip_ws(p + 1);
    if (p < t_.size() && t_[p] == close) {
      c.close = p;
      return c;
    }
    while (true) {
      Element e;
      e.start = p;
      if (c.object) {
        const std::size_t key_end = string_end(p);
        e.key = json::parse(t_.substr(p, key_end - p)).get<std::string>();
        p = skip_ws(key_end);
        if (p >= t_.size() || t_[p] != ':') throw JsonTextError("expected ':'");
        p = skip_ws(p + 1);
      }
      e.value_start = p;
      e.value_end = value_end(p);
      c.elements.push_back(e);
      p = skip_ws(e.value_end);
      if (p >= t_.size()) throw JsonTextError("unexpected end of JSON");
      if (t_[p] == ',') {
        p = skip_ws(p + 1);
        continue;
      }
      if (t_[p] != close) throw JsonTextError("expected ',' or a closing bracket");
      c.close = p;
      return c;
    }
  }

 private:
  const std::string& t_;
};

// The value spans along path: the start of the last value found and how far
// along the path it is.
struct Located {
  std::size_t value_start = 0;
  std::size_t value_end = 0;
  std::size_t depth = 0;  // path steps found
};

Located locate(const std::string& text, const JsonPath& path) {
  const Scanner s(text);
  Located at;
  at.value_start = s.skip_ws(0);
  at.value_end = s.value_end(at.value_start);
  for (const auto& step : path) {
    const char c = text[at.value_start];
    if (c != '{' && c != '[') return at;
    const Container k = s.container(at.value_start);
    const Element* found = nullptr;
    if (const auto* key = std::get_if<std::string>(&step); key && k.object) {
      // The last of duplicate keys, as the parser keeps.
      for (const auto& e : k.elements) {
        if (e.key == *key) found = &e;
      }
    } else if (const auto* index = std::get_if<std::size_t>(&step); index && !k.object && *index < k.elements.size()) {
      found = &k.elements[*index];
    }
    if (!found) return at;
    at.value_start = found->value_start;
    at.value_end = found->value_end;
    ++at.depth;
  }
  return at;
}

json::json_pointer pointer(const JsonPath& path, std::size_t depth) {
  json::json_pointer p;
  for (std::size_t i = 0; i < depth && i < path.size(); ++i) {
    if (const auto* key = std::get_if<std::string>(&path[i])) {
      p /= *key;
    } else {
      p /= std::get<std::size_t>(path[i]);
    }
  }
  return p;
}

// The indent of the line holding offset p.
std::string line_indent(const std::string& t, std::size_t p) {
  std::size_t line = t.rfind('\n', p == 0 ? 0 : p - 1);
  line = line == std::string::npos ? 0 : line + 1;
  std::size_t q = line;
  while (q < t.size() && (t[q] == ' ' || t[q] == '\t')) ++q;
  return t.substr(line, q - line);
}

}  // namespace

std::string to_string(const JsonPath& path) {
  std::string s;
  for (const auto& step : path) {
    s += "/";
    if (const auto* key = std::get_if<std::string>(&step)) {
      s += *key;
    } else {
      s += std::to_string(std::get<std::size_t>(step));
    }
  }
  return s.empty() ? "/" : s;
}

std::string compact_json(const json& v) {
  if (v.is_object()) {
    std::string s = "{";
    bool first = true;
    for (const auto& [k, x] : v.items()) {
      if (!first) s += ", ";
      first = false;
      s += json(k).dump() + ": " + compact_json(x);
    }
    return s + "}";
  }
  if (v.is_array()) {
    std::string s = "[";
    for (std::size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + compact_json(v[i]);
    return s + "]";
  }
  return v.dump();
}

JsonText::JsonText(std::string text) : text_(std::move(text)) {
  try {
    value_ = json::parse(text_);
  } catch (const json::parse_error& e) {
    throw JsonTextError(std::string("not valid JSON: ") + e.what());
  }
}

const json* JsonText::find(const JsonPath& path) const {
  const json* v = &value_;
  for (const auto& step : path) {
    if (const auto* key = std::get_if<std::string>(&step)) {
      if (!v->is_object() || !v->contains(*key)) return nullptr;
      v = &(*v)[*key];
    } else {
      const auto i = std::get<std::size_t>(step);
      if (!v->is_array() || i >= v->size()) return nullptr;
      v = &(*v)[i];
    }
  }
  return v;
}

void JsonText::replace(std::size_t begin, std::size_t end, const std::string& with, const json& expected) {
  std::string next = text_.substr(0, begin) + with + text_.substr(end);
  json parsed;
  try {
    parsed = json::parse(next);
  } catch (const json::parse_error& e) {
    throw JsonTextError(std::string("edit made the file invalid: ") + e.what());
  }
  if (parsed != expected) throw JsonTextError("edit changed more than it should");
  text_ = std::move(next);
  value_ = std::move(parsed);
}

void JsonText::set(const JsonPath& path, const json& v) {
  json expected = value_;
  const Located at = locate(text_, path);
  if (at.depth == path.size()) {
    expected[pointer(path, path.size())] = v;
    replace(at.value_start, at.value_end, compact_json(v), expected);
    return;
  }
  // Missing from step at.depth on: build what is missing, then add it to
  // the deepest container found.
  json add = v;
  for (std::size_t i = path.size(); i-- > at.depth + 1;) {
    if (!std::holds_alternative<std::string>(path[i])) {
      throw JsonTextError("no array at " + to_string(JsonPath(path.begin(), path.begin() + static_cast<long>(i))));
    }
    add = json{{std::get<std::string>(path[i]), add}};
  }
  const Scanner s(text_);
  const char open = text_[at.value_start];
  const auto& step = path[at.depth];
  const bool object_step = std::holds_alternative<std::string>(step);
  if ((open != '{' || !object_step) && (open != '[' || object_step)) {
    throw JsonTextError(to_string(JsonPath(path.begin(), path.begin() + static_cast<long>(at.depth))) +
                        (object_step ? " is not an object" : " is not an array"));
  }
  const Container k = s.container(at.value_start);
  if (!object_step && std::get<std::size_t>(step) != k.elements.size()) {
    throw JsonTextError("index past the end of " +
                        to_string(JsonPath(path.begin(), path.begin() + static_cast<long>(at.depth))));
  }
  const std::string item = object_step ? json(std::get<std::string>(step)).dump() + ": " + compact_json(add)
                                       : compact_json(add);
  {
    auto& parent = expected[pointer(path, at.depth)];
    if (object_step) {
      parent[std::get<std::string>(step)] = add;
    } else {
      parent.push_back(add);
    }
  }
  if (k.elements.empty()) {
    replace(k.open + 1, k.close, item, expected);
    return;
  }
  const Element& last = k.elements.back();
  // Members on their own lines: a new line with the last one's indent.
  const bool own_lines = text_.find('\n', k.open) < k.elements.front().start;
  const std::string sep = own_lines ? ",\n" + line_indent(text_, last.start) : ", ";
  replace(last.value_end, last.value_end, sep + item, expected);
}

void JsonText::remove(const JsonPath& path) {
  if (path.empty()) throw JsonTextError("cannot remove the whole document");
  const Located at = locate(text_, path);
  if (at.depth != path.size()) return;
  const JsonPath parent_path(path.begin(), path.end() - 1);
  const Located parent = locate(text_, parent_path);
  const Container k = Scanner(text_).container(parent.value_start);
  std::size_t i = 0;
  while (i < k.elements.size() && k.elements[i].value_start != at.value_start) ++i;
  json expected = value_;
  auto& p = expected[pointer(parent_path, parent_path.size())];
  if (k.object) {
    p.erase(std::get<std::string>(path.back()));
  } else {
    p.erase(std::get<std::size_t>(path.back()));
  }
  const Element& e = k.elements.at(i);
  if (k.elements.size() == 1) {
    replace(k.open + 1, k.close, "", expected);
  } else if (i > 0) {
    replace(k.elements[i - 1].value_end, e.value_end, "", expected);
  } else {
    replace(e.start, k.elements[1].start, "", expected);
  }
}

void JsonText::wipe() noexcept {
  if (!text_.empty()) {
    secure_zero(text_.data(), text_.size());
    text_.clear();
  }
  value_ = nlohmann::json();
}

}  // namespace retiretier
