/**
 * Copyright 2026 The Magma Authors.
 *
 * This source code is licensed under the BSD-style license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "lte/gateway/c/gnbd/src/DockerClient.hpp"

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "orc8r/gateway/c/common/logging/magma_logging.hpp"

namespace magma {
namespace lte {

namespace {

constexpr size_t MAX_RESPONSE_BYTES = 16 * 1024 * 1024;

class SocketFd {
 public:
  explicit SocketFd(int fd) : fd_(fd) {}
  ~SocketFd() {
    if (fd_ >= 0) close(fd_);
  }
  SocketFd(const SocketFd&) = delete;
  SocketFd& operator=(const SocketFd&) = delete;
  int get() const { return fd_; }

 private:
  int fd_;
};

bool send_all(int fd, const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    ssize_t n = send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

bool parse_json_body(const HttpResponse& response, nlohmann::json* body) {
  if (response.status != 200) return false;
  auto parsed = nlohmann::json::parse(response.body, nullptr, false);
  if (parsed.is_discarded()) return false;
  *body = std::move(parsed);
  return true;
}

}  // namespace

DockerClient::DockerClient(std::string socket_path,
                           std::chrono::milliseconds timeout)
    : socket_path_(std::move(socket_path)), timeout_(timeout) {}

bool DockerClient::get(const std::string& path, HttpResponse* response) const {
  struct sockaddr_un addr {};
  if (socket_path_.size() >= sizeof(addr.sun_path)) {
    MLOG(MERROR) << "Docker socket path too long: " << socket_path_;
    return false;
  }
  SocketFd fd(socket(AF_UNIX, SOCK_STREAM, 0));
  if (fd.get() < 0) return false;

  struct timeval tv {};
  tv.tv_sec = timeout_.count() / 1000;
  tv.tv_usec = (timeout_.count() % 1000) * 1000;
  setsockopt(fd.get(), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd.get(), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  addr.sun_family = AF_UNIX;
  std::strncpy(addr.sun_path, socket_path_.c_str(), sizeof(addr.sun_path) - 1);
  if (connect(fd.get(), reinterpret_cast<struct sockaddr*>(&addr),
              sizeof(addr)) != 0) {
    MLOG(MDEBUG) << "Cannot connect to " << socket_path_ << ": "
                 << std::strerror(errno);
    return false;
  }

  std::string request =
      "GET " + path + " HTTP/1.0\r\nHost: docker\r\nAccept: */*\r\n\r\n";
  if (!send_all(fd.get(), request)) return false;

  std::string raw;
  char buffer[8192];
  while (true) {
    ssize_t n = recv(fd.get(), buffer, sizeof(buffer), 0);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return false;
    if (n == 0) break;
    raw.append(buffer, static_cast<size_t>(n));
    if (raw.size() > MAX_RESPONSE_BYTES) return false;
  }
  return parse_http_response(raw, response);
}

bool DockerClient::ping() const {
  HttpResponse response;
  return get("/_ping", &response) && response.status == 200;
}

bool DockerClient::version(nlohmann::json* version) const {
  HttpResponse response;
  return get("/version", &response) && parse_json_body(response, version);
}

bool DockerClient::list_containers(const std::vector<std::string>& names,
                                   nlohmann::json* containers) const {
  nlohmann::json name_filters = nlohmann::json::array();
  for (const auto& name : names) {
    name_filters.push_back("^/" + name + "$");
  }
  nlohmann::json filters = {{"name", name_filters}};
  HttpResponse response;
  return get("/containers/json?all=1&filters=" + url_encode(filters.dump()),
             &response) &&
         parse_json_body(response, containers);
}

InspectResult DockerClient::inspect_container(const std::string& name) const {
  InspectResult result;
  HttpResponse response;
  if (!get("/containers/" + url_encode(name) + "/json", &response)) {
    return result;
  }
  if (response.status == 404) {
    result.status = InspectStatus::NOT_FOUND;
  } else if (parse_json_body(response, &result.container)) {
    result.status = InspectStatus::FOUND;
  }
  return result;
}

bool parse_http_response(const std::string& raw, HttpResponse* response) {
  auto header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos) return false;
  auto line_end = raw.find("\r\n");
  std::string status_line = raw.substr(0, line_end);

  char version[16] = {0};
  if (std::sscanf(status_line.c_str(), "%15s %d", version, &response->status) !=
          2 ||
      std::strncmp(version, "HTTP/", 5) != 0) {
    return false;
  }
  response->body = raw.substr(header_end + 4);
  return true;
}

std::string url_encode(const std::string& value) {
  static const char* hex = "0123456789ABCDEF";
  std::string encoded;
  for (unsigned char c : value) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      encoded += static_cast<char>(c);
    } else {
      encoded += '%';
      encoded += hex[c >> 4];
      encoded += hex[c & 0x0F];
    }
  }
  return encoded;
}

}  // namespace lte
}  // namespace magma
