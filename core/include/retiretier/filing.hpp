#pragma once

#include <string>

#include "retiretier/date.hpp"

namespace retiretier {

enum class FilingStatus { Single, MarriedJoint, MarriedSeparate, HeadOfHousehold, QualifyingSurvivingSpouse };

// "single", "mfj", "mfs", "hoh", "qss".
std::string status_key(FilingStatus s);
FilingStatus parse_filing_status(const std::string& key);
bool is_married(FilingStatus s);  // mfj or mfs

// How a household files for one tax year: the one description every
// calculation takes, so a filing fact cannot be mapped two different ways.
struct Filing {
  FilingStatus status = FilingStatus::MarriedJoint;
  // Married filing separately only: lived with the spouse at any time during
  // the year. That changes the Social Security base amount (to $0) and the
  // IRMAA column. Setting it for any other status is an error.
  bool lived_with_spouse = false;
};

// The threshold column shared by Social Security taxation (Pub. 915) and
// IRMAA (CMS tables), as used in rule ids:
//   "joint"                  married filing jointly
//   "mfs_lived_with_spouse"  married filing separately, lived together
//   "individual"             everyone else: single, head of household,
//                            qualifying surviving spouse, and married
//                            filing separately who lived apart all year
// Throws std::invalid_argument if lived_with_spouse is set for a status
// other than married filing separately.
std::string threshold_column(const Filing& filing);

// Whether someone born on `birth` has attained `age` by the end of `year`.
// For federal tax a person attains an age the day before the birthday
// (Pub. 554), so someone born on January 1 reaches it in the prior year.
bool attained_age_by_year_end(const Date& birth, int age, int year);

}  // namespace retiretier
