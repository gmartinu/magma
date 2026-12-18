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

#include <lte/protos/mconfig/mconfigs.pb.h>

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "lte/gateway/c/gnbd/src/DockerClient.hpp"
#include "orc8r/gateway/c/common/service303/MagmaService.hpp"

namespace magma {
namespace lte {

extern const char* const GNB_COMPONENT_STATE_TYPE;
extern const char* const STATE_MISSING;
extern const char* const STATE_UNKNOWN;

struct GnbComponent {
  std::string container_name;
  std::string role;
};

std::vector<GnbComponent> components_from_mconfig(
    const magma::mconfig::GnbD& mconfig);

/**
 * Reads the gateway hardware ID from the snowflake file, trimmed. Returns an
 * empty string when the file cannot be read.
 */
std::string read_hardware_id(const std::string& snowflake_path);

/**
 * Turns the Docker view of the configured gNB components into one
 * gnb_component operational state per component.
 */
class GnbComponents {
 public:
  /**
   * State keys are unique per network, not per gateway, so each device ID is
   * prefixed with hardware_id: RAN hosts running identically named containers
   * must not overwrite each other's state.
   */
  GnbComponents(std::shared_ptr<DockerClient> docker,
                std::vector<GnbComponent> components, std::string hardware_id);

  service303::States get_operational_states() const;
  std::vector<nlohmann::json> collect() const;

 private:
  std::shared_ptr<DockerClient> docker_;
  std::vector<GnbComponent> components_;
  std::string hardware_id_;
};

nlohmann::json component_state(const GnbComponent& component,
                               const nlohmann::json& container);
nlohmann::json component_state(const GnbComponent& component,
                               const std::string& state);

}  // namespace lte
}  // namespace magma
