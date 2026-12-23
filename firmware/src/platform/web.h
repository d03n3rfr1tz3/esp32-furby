// The web interface: one static page and the JSON calls behind it (furby_app/web_api.h).
#pragma once

#include <functional>
#include <string>

#include "furby_app/web_api.h"

namespace web {

using Handler = std::function<furby::WebReply(const std::string& method, const std::string& path,
                                              const std::string& body)>;

// `handler` is called from the server's own task.
void begin(Handler handler);

}  // namespace web
