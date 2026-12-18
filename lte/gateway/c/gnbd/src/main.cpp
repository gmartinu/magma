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
#include <lte/protos/mconfig/mconfigs.pb.h>
#include <yaml-cpp/yaml.h>

#include <memory>
#include <string>

#include "lte/gateway/c/gnbd/src/DockerClient.hpp"
#include "lte/gateway/c/gnbd/src/GnbComponents.hpp"
#include "orc8r/gateway/c/common/config/MConfigLoader.hpp"
#include "orc8r/gateway/c/common/config/ServiceConfigLoader.hpp"
#include "orc8r/gateway/c/common/logging/magma_logging.hpp"
#include "orc8r/gateway/c/common/logging/magma_logging_init.hpp"
#include "orc8r/gateway/c/common/service303/MagmaService.hpp"

#define GNBD_SERVICE "gnbd"
#define GNBD_VERSION "1.0"
#define DEFAULT_DOCKER_SOCKET "/var/run/docker.sock"
#define SNOWFLAKE_PATH "/etc/snowflake"

static magma::mconfig::GnbD load_mconfig() {
  magma::mconfig::GnbD mconfig;
  if (!magma::load_service_mconfig_from_file(GNBD_SERVICE, &mconfig)) {
    MLOG(MERROR) << "Unable to load mconfig for gnbd, using default";
    mconfig.set_log_level(magma::orc8r::LogLevel::INFO);
  }
  return mconfig;
}

int main(void) {
  magma::init_logging(GNBD_SERVICE);

  auto mconfig = load_mconfig();
  auto config = magma::ServiceConfigLoader{}.load_service_config(GNBD_SERVICE);
  magma::set_verbosity(
      magma::get_log_verbosity_from_mconfig(mconfig.log_level()));

  std::string socket_path = config["docker_socket"].IsDefined()
                                ? config["docker_socket"].as<std::string>()
                                : DEFAULT_DOCKER_SOCKET;
  auto docker = std::make_shared<magma::lte::DockerClient>(socket_path);
  nlohmann::json version;
  if (docker->version(&version)) {
    MLOG(MINFO) << "Connected to Docker "
                << version.value("Version", std::string("unknown")) << " at "
                << socket_path;
  } else {
    MLOG(MWARNING) << "Docker is not reachable at " << socket_path;
  }

  auto hardware_id = magma::lte::read_hardware_id(SNOWFLAKE_PATH);
  if (hardware_id.empty()) {
    MLOG(MERROR) << "Cannot read the hardware ID from " << SNOWFLAKE_PATH;
    return 1;
  }
  auto components = std::make_shared<magma::lte::GnbComponents>(
      docker, magma::lte::components_from_mconfig(mconfig), hardware_id);
  MLOG(MINFO) << "Starting gnbd, watching " << mconfig.components_size()
              << " gNB components";

  magma::service303::MagmaService server(GNBD_SERVICE, GNBD_VERSION);
  server.SetOperationalStatesCallback(
      [components]() { return components->get_operational_states(); });
  server.Start();
  server.WaitForShutdown();
  return 0;
}
