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
#include <gtest/gtest.h>
#include <lte/protos/mconfig/mconfigs.pb.h>

#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "lte/gateway/c/gnbd/src/GnbComponents.hpp"
#include "lte/gateway/c/gnbd/test/FakeDockerServer.hpp"

namespace magma {
namespace lte {

namespace {

const char* const RUNNING_CU = R"({
  "Id": "abc123",
  "RestartCount": 2,
  "Config": {"Image": "ocudu/gnb:dev"},
  "State": {"Status": "running", "ExitCode": 0,
            "StartedAt": "2026-12-18T10:00:00Z"}
})";

std::string list_path(const std::vector<std::string>& names) {
  nlohmann::json filters = nlohmann::json::array();
  for (const auto& name : names) filters.push_back("^/" + name + "$");
  return "/containers/json?all=1&filters=" +
         url_encode(nlohmann::json({{"name", filters}}).dump());
}

}  // namespace

TEST(GnbComponentsTest, ReportsRunningAndMissingComponents) {
  FakeDockerServer server;
  server.respond(list_path({"ocudu-cu", "ocudu-du"}), 200,
                 R"([{"Id":"abc123","Names":["/ocudu-cu"]}])");
  server.respond("/containers/ocudu-cu/json", 200, RUNNING_CU);
  GnbComponents components(std::make_shared<DockerClient>(server.socket_path()),
                           {{"ocudu-cu", "cu"}, {"ocudu-du", "du"}}, "hw1");

  auto states = components.get_operational_states();
  ASSERT_EQ(2u, states.size());

  auto cu = states.front();
  EXPECT_EQ("gnb_component", cu["type"]);
  EXPECT_EQ("hw1/ocudu-cu", cu["device_id"]);
  auto cu_value = nlohmann::json::parse(cu["value"]);
  EXPECT_EQ(nlohmann::json({{"container_name", "ocudu-cu"},
                            {"role", "cu"},
                            {"state", "running"},
                            {"container_id", "abc123"},
                            {"image", "ocudu/gnb:dev"},
                            {"exit_code", 0},
                            {"restart_count", 2},
                            {"started_at", "2026-12-18T10:00:00Z"}}),
            cu_value);

  auto du = states.back();
  EXPECT_EQ("hw1/ocudu-du", du["device_id"]);
  EXPECT_EQ(nlohmann::json({{"container_name", "ocudu-du"},
                            {"role", "du"},
                            {"state", "missing"}}),
            nlohmann::json::parse(du["value"]));

  for (const auto& line : server.request_lines()) {
    EXPECT_EQ(0u, line.rfind("GET ", 0)) << line;
  }
}

TEST(GnbComponentsTest, ExitedContainerKeepsExitCode) {
  GnbComponent du{"ocudu-du", "du"};
  auto state = component_state(
      du, nlohmann::json::parse(
              R"({"Id":"d1","State":{"Status":"exited","ExitCode":137}})"));
  EXPECT_EQ("exited", state["state"]);
  EXPECT_EQ(137, state["exit_code"]);
  EXPECT_EQ(0, state["restart_count"]);
  EXPECT_EQ("", state["image"]);
}

TEST(GnbComponentsTest, InspectErrorReportsUnknown) {
  FakeDockerServer server;
  server.respond(list_path({"ocudu-cu"}), 200,
                 R"([{"Id":"abc123","Names":["/ocudu-cu"]}])");
  server.respond("/containers/ocudu-cu/json", 500, R"({"message":"boom"})");
  GnbComponents components(std::make_shared<DockerClient>(server.socket_path()),
                           {{"ocudu-cu", "cu"}}, "hw1");

  auto states = components.collect();
  ASSERT_EQ(1u, states.size());
  EXPECT_EQ("unknown", states[0]["state"]);
}

TEST(GnbComponentsTest, UnreachableDockerReportsUnknown) {
  GnbComponents components(
      std::make_shared<DockerClient>("/tmp/gnbd_test_no_such_dir/docker.sock"),
      {{"ocudu-cu", "cu"}, {"ocudu-du", "du"}}, "hw1");

  auto states = components.collect();
  ASSERT_EQ(2u, states.size());
  EXPECT_EQ("unknown", states[0]["state"]);
  EXPECT_EQ("unknown", states[1]["state"]);
}

TEST(GnbComponentsTest, NoComponentsReportsNothing) {
  GnbComponents components(
      std::make_shared<DockerClient>("/tmp/gnbd_test_no_such_dir/docker.sock"),
      {}, "hw1");
  EXPECT_TRUE(components.get_operational_states().empty());
}

TEST(GnbComponentsTest, ComponentsFromMconfig) {
  magma::mconfig::GnbD mconfig;
  auto* component = mconfig.add_components();
  component->set_container_name("ocudu-cu");
  component->set_role("cu");

  auto components = components_from_mconfig(mconfig);
  ASSERT_EQ(1u, components.size());
  EXPECT_EQ("ocudu-cu", components[0].container_name);
  EXPECT_EQ("cu", components[0].role);
}

TEST(GnbComponentsTest, ReadHardwareIdTrimsTrailingWhitespace) {
  std::string path = testing::TempDir() + "gnbd_test_snowflake";
  std::ofstream(path) << "4b4f6d2c-hw\n";
  EXPECT_EQ("4b4f6d2c-hw", read_hardware_id(path));
  std::remove(path.c_str());
  EXPECT_EQ("", read_hardware_id(path));
}

}  // namespace lte
}  // namespace magma
