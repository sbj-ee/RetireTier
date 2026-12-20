#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

// Editing a JSON file's text in place: a change rewrites only the value it
// changes, so the rest of the file keeps its layout, spacing and key order.
// Every change is checked by parsing the new text: it must equal the old
// document with just that change, or the change is refused.

namespace retiretier {

struct JsonTextError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

using JsonPath = std::vector<std::variant<std::string, std::size_t>>;

// "/people/0/name", for messages.
std::string to_string(const JsonPath& path);

class JsonText {
 public:
  // Throws JsonTextError if the text is not valid JSON.
  explicit JsonText(std::string text);

  const std::string& text() const { return text_; }
  const nlohmann::json& value() const { return value_; }

  // The value at path, or null if any part is missing.
  const nlohmann::json* find(const JsonPath& path) const;

  // Sets the value at path. A missing object member is added after the
  // object's last member, on its own line when the object's members are on
  // their own lines; missing objects on the way are created. An array index
  // may be one past the end, to append. Throws JsonTextError when the path
  // runs through something that is not an object or array.
  void set(const JsonPath& path, const nlohmann::json& v);

  // Removes the member or element at path, with its comma. Missing: nothing.
  void remove(const JsonPath& path);

  // Overwrites the underlying JSON text buffer with zeros and clears the parsed value.
  void wipe() noexcept;

 private:
  void replace(std::size_t begin, std::size_t end, const std::string& with, const nlohmann::json& expected);

  std::string text_;
  nlohmann::json value_;
};

// A value written as the files are: {"a": 1, "b": [2, 3]}.
std::string compact_json(const nlohmann::json& v);

}  // namespace retiretier
