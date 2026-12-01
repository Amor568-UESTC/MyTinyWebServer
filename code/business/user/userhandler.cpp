#include "userhandler.h"

Business::Response Business::HandleUser(const UserService& users, void* context, bool isLogin,
                                        const FormUrlencoded::Fields& fields) {
    const bool accepted = users.Verify(context, FormUrlencoded::Get(fields, "username"),
                                       FormUrlencoded::Get(fields, "password"), isLogin);
    return Response::File(accepted ? "/welcome.html" : "/error.html");
}
