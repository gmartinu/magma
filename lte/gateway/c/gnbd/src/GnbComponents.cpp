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
#include "lte/gateway/c/gnbd/src/GnbComponents.hpp"

#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "orc8r/gateway/c/common/logging/magma_logging.hpp"

namespace magma {
namespace lte {

const char* const GNB_COMPONENT_STATE_TYPE = "gnb_component";
const char* const STATE_MISSING = "missing";
const char* const STATE_UNKNOWN = "unknown";

namespace {

template <typename T>
T value_or(const nlohmann::json& object,
           const nlohmann::json::json_pointer& ptr, T fallback) {
  try {
    const auto& value = object.at(ptr);
    return value.is_null() ? fallback : value.get<T>();
  } catch (const nlohmann::json::exception&) {
    return fallback;
  }
}

std::set<std::string> present_container_names(const nlohmann::json& listed) {
  std::set<std::string> names;
  for (const auto& container : listed) {
    auto container_names = container.find("Names");
    if (container_names == container.end() || !container_names->is_array()) {
      continue;
    }
    for (const auto& name : *container_names) {
      if (!name.is_string()) continue;
      auto value = name.get<std::string>();
      names.insert(!value.empty() && value[0] == '/' ? value.substr(1) : value);
    }
  }
  return names;
}

}  // namespace

std::vector<GnbComponent> components_from_mconfig(
    const magma::mconfig::GnbD& mconfig) {
  std::vector<GnbComponent> components;
  for (const auto& component : mconfig.components()) {
    components.push_back({component.container_name(), component.role()});
  }
  return components;
}

std::string read_hardware_id(const std::string& snowflake_path) {
  std::ifstream input(snowflake_path);
  std::stringstream buffer;
  buffer << input.rdbuf();
  auto hardware_id = buffer.str();
  auto end = hardware_id.find_last_not_of(" \t\r\n");
  return end == std::string::npos ? "" : hardware_id.substr(0, end + 1);
}

GnbComponents::GnbComponents(std::shared_ptr<DockerClient> docker,
                             std::vector<GnbComponent> components,
                             std::string hardware_id)
    : docker_(std::move(docker)),
      components_(std::move(components)),
      hardware_id_(std::move(hardware_id)) {}

nlohmann::json component_state(const GnbComponent& component,
                               const std::string& state) {
  return {
      {"container_name", component.container_name},
      {"role", component.role},
      {"state", state},
  };
}

nlohmann::json component_state(const GnbComponent& component,
                               const nlohmann::json& container) {
  using ptr = nlohmann::json::json_pointer;
  auto state = component_state(
      component,
      value_or<std::string>(container, ptr("/State/Status"), STATE_UNKNOWN));
  state["container_id"] = value_or<std::string>(container, ptr("/Id"), "");
  state["image"] = value_or<std::string>(container, ptr("/Config/Image"), "");
  state["exit_code"] = value_or<int64_t>(container, ptr("/State/ExitCode"), 0);
  state["restart_count"] =
      value_or<int64_t>(container, ptr("/RestartCount"), 0);
  state["started_at"] =
      value_or<std::string>(container, ptr("/State/StartedAt"), "");
  return state;
}

std::vector<nlohmann::json> GnbComponents::collect() const {
  std::vector<nlohmann::json> states;
  if (components_.empty()) return states;

  std::vector<std::string> names;
  for (const auto& component : components_) {
    names.push_back(component.container_name);
  }
  nlohmann::json listed;
  bool docker_reachable = docker_->list_containers(names, &listed);
  if (!docker_reachable) {
    MLOG(MWARNING) << "Docker is unreachable, reporting gNB components as "
                   << STATE_UNKNOWN;
  }
  auto present = docker_reachable ? present_container_names(listed)
                                  : std::set<std::string>();

  for (const auto& component : components_) {
    if (!docker_reachable) {
      states.push_back(component_state(component, std::string(STATE_UNKNOWN)));
      continue;
    }
    if (present.count(component.container_name) == 0) {
      states.push_back(component_state(component, std::string(STATE_MISSING)));
      continue;
    }
    auto inspected = docker_->inspect_container(component.container_name);
    switch (inspected.status) {
      case InspectStatus::FOUND:
        states.push_back(component_state(component, inspected.container));
        break;
      case InspectStatus::NOT_FOUND:
        states.push_back(
            component_state(component, std::string(STATE_MISSING)));
        break;
      case InspectStatus::ERROR:
        states.push_back(
            component_state(component, std::string(STATE_UNKNOWN)));
        break;
    }
  }
  return states;
}

service303::States GnbComponents::get_operational_states() const {
  service303::States states;
  for (const auto& state : collect()) {
    states.push_back({
        {"type", GNB_COMPONENT_STATE_TYPE},
        {"device_id",
         hardware_id_ + "/" + state["container_name"].get<std::string>()},
        {"value", state.dump()},
    });
  }
  return states;
}

}  // namespace lte
}  // namespace magma
