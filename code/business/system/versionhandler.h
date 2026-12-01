#pragma once

#include "../common/businessresponse.h"

namespace Business {

Response HandleVersion(std::string_view method, std::string_view version);

} //namespace Business
