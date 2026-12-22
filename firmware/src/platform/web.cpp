#include "platform/web.h"

#include <esp_http_server.h>
#include <mbedtls/base64.h>

#include <cstring>
#include <new>

#include "config.h"
#include "furby_core/log.h"

extern const char kPage[] asm("_binary_web_index_html_start");

namespace web {
namespace {

constexpr const char* kTag = "web";
constexpr const char* kUser = "furby";

Handler handler;
std::string expected_authorization;

std::string header(httpd_req_t* request, const char* name) {
  std::string value(httpd_req_get_hdr_value_len(request, name), '\0');
  if (value.empty() ||
      httpd_req_get_hdr_value_str(request, name, value.data(), value.size() + 1) != ESP_OK) {
    return {};
  }
  return value;
}

// Takes the same time wherever the first difference is.
bool sameSecret(const std::string& given, const std::string& expected) {
  uint8_t difference = given.size() == expected.size() ? 0 : 1;
  for (size_t i = 0; i < given.size(); ++i) {
    difference |= static_cast<uint8_t>(given[i] ^ expected[i % expected.size()]);
  }
  return difference == 0;
}

const char* statusLine(int status) {
  switch (status) {
    case 200:
      return "200 OK";
    case 400:
      return "400 Bad Request";
    case 401:
      return "401 Unauthorized";
    case 404:
      return "404 Not Found";
    case 405:
      return "405 Method Not Allowed";
    case 409:
      return "409 Conflict";
    case 413:
      return "413 Content Too Large";
    case 415:
      return "415 Unsupported Media Type";
    case 422:
      return "422 Unprocessable Content";
    default:
      return "503 Service Unavailable";
  }
}

void beginReply(httpd_req_t* request, int status, const char* type) {
  httpd_resp_set_status(request, statusLine(status));
  httpd_resp_set_type(request, type);
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
}

esp_err_t reply(httpd_req_t* request, int status, const char* type, const char* body, size_t size) {
  beginReply(request, status, type);
  return httpd_resp_send(request, body, static_cast<ssize_t>(size));
}

// Refusing before the body was read leaves the connection in an undefined place: close it.
esp_err_t refuse(httpd_req_t* request, int status) {
  reply(request, status, "application/json", "{}", 2);
  return request->content_len > 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t serve(httpd_req_t* request) {
  if (!sameSecret(header(request, "Authorization"), expected_authorization)) {
    httpd_resp_set_hdr(request, "WWW-Authenticate", "Basic realm=\"Furby\"");
    return refuse(request, 401);
  }
  const std::string path(request->uri, strcspn(request->uri, "?"));
  if (request->method == HTTP_GET && path == "/") {
    return reply(request, 200, "text/html; charset=utf-8", kPage, strlen(kPage));
  }

  const char* method = "GET";
  if (request->method != HTTP_GET) {
    method = request->method == HTTP_POST ? "POST" : request->method == HTTP_PUT ? "PUT" : "DELETE";
    // Browsers attach the password to requests that other pages make, too. They do not let them
    // set this type without asking first.
    if (header(request, "Content-Type").rfind("application/json", 0) != 0) {
      return refuse(request, 415);
    }
  }
  if (request->content_len > furby::kMaxWebBody) return refuse(request, 413);
  std::string body(request->content_len, '\0');
  size_t received = 0;
  while (received < body.size()) {
    const int count = httpd_req_recv(request, body.data() + received, body.size() - received);
    if (count <= 0) return ESP_FAIL;
    received += static_cast<size_t>(count);
  }
  furby::WebReply result = handler(method, path, body);
  if (!result.more) {
    return reply(request, result.status, "application/json", result.body.data(),
                 result.body.size());
  }
  beginReply(request, result.status, "application/json");
  do {
    const esp_err_t sent = httpd_resp_send_chunk(request, result.body.data(),
                                                 static_cast<ssize_t>(result.body.size()));
    if (sent != ESP_OK) return sent;
  } while (result.more(result.body));
  return httpd_resp_send_chunk(request, nullptr, 0);
}

// The page is a convenience. When memory runs short, it has to give way, not the whole device.
esp_err_t serveSafely(httpd_req_t* request) {
  try {
    return serve(request);
  } catch (const std::bad_alloc&) {
    FURBY_LOGE(kTag, "out of memory");
    return ESP_FAIL;  // closes the connection
  }
}

}  // namespace

void begin(Handler request_handler) {
  handler = std::move(request_handler);
  const std::string credentials = std::string(kUser) + ":" + FURBY_ADMIN_PASSWORD;
  unsigned char encoded[128];
  size_t size = 0;
  if (mbedtls_base64_encode(encoded, sizeof(encoded), &size,
                            reinterpret_cast<const unsigned char*>(credentials.data()),
                            credentials.size()) != 0) {
    FURBY_LOGE(kTag, "the admin password is too long, no web interface");
    return;
  }
  expected_authorization = "Basic " + std::string(reinterpret_cast<char*>(encoded), size);

  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.task_priority = 1;
  config.core_id = 0;
  config.stack_size = 8192;
  config.max_req_hdr_len = 2048;
  config.max_open_sockets = 4;
  config.lru_purge_enable = true;
  config.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t server = nullptr;
  if (httpd_start(&server, &config) != ESP_OK) {
    FURBY_LOGE(kTag, "could not start");
    return;
  }
  for (const httpd_method_t method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
    httpd_uri_t route = {};
    route.uri = "/*";
    route.method = method;
    route.handler = serveSafely;
    httpd_register_uri_handler(server, &route);
  }
  FURBY_LOGI(kTag, "http://%s.local/, user %s", FURBY_HOSTNAME, kUser);
}

}  // namespace web
