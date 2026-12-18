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

#include <chrono>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace magma {
namespace lte {

struct HttpResponse {
  int status = 0;
  std::string body;
};

enum class InspectStatus { FOUND, NOT_FOUND, ERROR };

struct InspectResult {
  InspectStatus status = InspectStatus::ERROR;
  nlohmann::json container;
};

/**
 * Read-only client for the Docker Engine API over its local Unix socket.
 * It only ever sends GET requests, as HTTP/1.0 so the daemon closes the
 * connection after the response instead of using chunked encoding.
 */
class DockerClient {
 public:
  explicit DockerClient(
      std::string socket_path,
      std::chrono::milliseconds timeout = std::chrono::seconds(5));

  bool ping() const;
  bool version(nlohmann::json* version) const;
  // Lists containers (running or not) whose name matches one of `names`.
  bool list_containers(const std::vector<std::string>& names,
                       nlohmann::json* containers) const;
  InspectResult inspect_container(const std::string& name) const;

  bool get(const std::string& path, HttpResponse* response) const;

 private:
  std::string socket_path_;
  std::chrono::milliseconds timeout_;
};

bool parse_http_response(const std::string& raw, HttpResponse* response);
std::string url_encode(const std::string& value);

}  // namespace lte
}  // namespace magma
