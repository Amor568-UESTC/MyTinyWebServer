#pragma once

#include "userservice.h"
#include "../common/businessresponse.h"
#include "../../http/formurlencoded.h"

namespace Business {

Response HandleUser(const UserService& users, void* context, bool isLogin, const FormUrlencoded::Fields& fields);

} //namespace Business
