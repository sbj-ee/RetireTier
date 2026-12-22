#include "retiretier/filing.hpp"

#include <stdexcept>

namespace retiretier {

std::string status_key(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single: return "single";
    case FilingStatus::MarriedJoint: return "mfj";
    case FilingStatus::MarriedSeparate: return "mfs";
    case FilingStatus::HeadOfHousehold: return "hoh";
    case FilingStatus::QualifyingSurvivingSpouse: return "qss";
  }
  throw std::logic_error("unknown filing status");
}

FilingStatus parse_filing_status(const std::string& key) {
  if (key == "single") return FilingStatus::Single;
  if (key == "mfj") return FilingStatus::MarriedJoint;
  if (key == "mfs") return FilingStatus::MarriedSeparate;
  if (key == "hoh") return FilingStatus::HeadOfHousehold;
  if (key == "qss") return FilingStatus::QualifyingSurvivingSpouse;
  throw std::invalid_argument("unknown filing status '" + key + "'");
}

bool is_married(FilingStatus s) { return s == FilingStatus::MarriedJoint || s == FilingStatus::MarriedSeparate; }

std::string threshold_column(const Filing& filing) {
  if (filing.lived_with_spouse && filing.status != FilingStatus::MarriedSeparate) {
    throw std::invalid_argument("lived_with_spouse is only valid for mfs (Married Filing Separately) and should be "
                                "omitted/unset for mfj and other filing statuses (status is " +
                                status_key(filing.status) + ")");
  }
  switch (filing.status) {
    case FilingStatus::MarriedJoint: return "joint";
    case FilingStatus::MarriedSeparate: return filing.lived_with_spouse ? "mfs_lived_with_spouse" : "individual";
    case FilingStatus::Single:
    case FilingStatus::HeadOfHousehold:
    case FilingStatus::QualifyingSurvivingSpouse: return "individual";
  }
  throw std::logic_error("unknown filing status");
}

bool attained_age_by_year_end(const Date& birth, int age, int year) {
  if (!is_valid_date(birth.year, birth.month, birth.day)) throw std::invalid_argument("invalid birth date");
  const int birthday_year = birth.year + age;
  if (birthday_year <= year) return true;
  // Born January 1: attains the age on December 31 of the year before.
  return birthday_year == year + 1 && birth.month == 1 && birth.day == 1;
}

}  // namespace retiretier
