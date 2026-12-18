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
#pragma once

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace magma {
namespace lte {

// Serves canned HTTP responses on a Unix socket and records request lines.
class FakeDockerServer {
 public:
  FakeDockerServer() {
    char dir_template[] = "/tmp/gnbd_test_XXXXXX";
    dir_ = mkdtemp(dir_template);
    socket_path_ = dir_ + "/docker.sock";
    listen_fd_ = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, socket_path_.c_str(),
                 sizeof(addr.sun_path) - 1);
    bind(listen_fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
    listen(listen_fd_, 8);
    thread_ = std::thread([this]() { serve(); });
  }

  ~FakeDockerServer() {
    stopping_ = true;
    shutdown(listen_fd_, SHUT_RDWR);
    close(listen_fd_);
    thread_.join();
    unlink(socket_path_.c_str());
    rmdir(dir_.c_str());
  }

  void respond(const std::string& path, int status, const std::string& body) {
    std::lock_guard<std::mutex> lock(mutex_);
    responses_[path] = "HTTP/1.0 " + std::to_string(status) +
                       " Status\r\nContent-Type: application/json\r\n"
                       "Content-Length: " +
                       std::to_string(body.size()) + "\r\n\r\n" + body;
  }

  std::vector<std::string> request_lines() {
    std::lock_guard<std::mutex> lock(mutex_);
    return request_lines_;
  }

  const std::string& socket_path() const { return socket_path_; }

 private:
  void serve() {
    while (!stopping_) {
      int fd = accept(listen_fd_, nullptr, nullptr);
      if (fd < 0) return;
      std::string request;
      char buffer[4096];
      while (request.find("\r\n\r\n") == std::string::npos) {
        ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) break;
        request.append(buffer, static_cast<size_t>(n));
      }
      std::string line = request.substr(0, request.find("\r\n"));
      std::string path = line.substr(line.find(' ') + 1);
      path = path.substr(0, path.find(' '));
      std::string response =
          "HTTP/1.0 404 Not Found\r\n\r\n{\"message\":\"no such route\"}";
      {
        std::lock_guard<std::mutex> lock(mutex_);
        request_lines_.push_back(line);
        auto it = responses_.find(path);
        if (it != responses_.end()) response = it->second;
      }
      send(fd, response.data(), response.size(), MSG_NOSIGNAL);
      close(fd);
    }
  }

  std::string dir_;
  std::string socket_path_;
  int listen_fd_ = -1;
  std::atomic<bool> stopping_{false};
  std::thread thread_;
  std::mutex mutex_;
  std::map<std::string, std::string> responses_;
  std::vector<std::string> request_lines_;
};

}  // namespace lte
}  // namespace magma
