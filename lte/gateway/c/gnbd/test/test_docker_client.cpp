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

#include <string>

#include "lte/gateway/c/gnbd/src/DockerClient.hpp"
#include "lte/gateway/c/gnbd/test/FakeDockerServer.hpp"

namespace magma {
namespace lte {

TEST(DockerClientTest, PingVersionAndRequestShape) {
  FakeDockerServer server;
  server.respond("/_ping", 200, "OK");
  server.respond("/version", 200,
                 R"({"Version":"27.3.1","ApiVersion":"1.47"})");
  DockerClient client(server.socket_path());

  EXPECT_TRUE(client.ping());
  nlohmann::json version;
  ASSERT_TRUE(client.version(&version));
  EXPECT_EQ("27.3.1", version["Version"].get<std::string>());

  auto lines = server.request_lines();
  ASSERT_EQ(2u, lines.size());
  EXPECT_EQ("GET /_ping HTTP/1.0", lines[0]);
  EXPECT_EQ("GET /version HTTP/1.0", lines[1]);
}

TEST(DockerClientTest, ListContainersSendsEncodedNameFilter) {
  FakeDockerServer server;
  std::string path = "/containers/json?all=1&filters=" +
                     url_encode(R"({"name":["^/ocudu-cu$","^/ocudu-du$"]})");
  server.respond(path, 200, R"([{"Id":"abc","Names":["/ocudu-cu"]}])");
  DockerClient client(server.socket_path());

  nlohmann::json listed;
  ASSERT_TRUE(client.list_containers({"ocudu-cu", "ocudu-du"}, &listed));
  ASSERT_EQ(1u, listed.size());
  EXPECT_EQ("abc", listed[0]["Id"].get<std::string>());
  EXPECT_EQ("GET " + path + " HTTP/1.0", server.request_lines().at(0));
}

TEST(DockerClientTest, InspectDistinguishesFoundMissingAndError) {
  FakeDockerServer server;
  server.respond("/containers/ocudu-cu/json", 200, R"({"Id":"abc"})");
  server.respond("/containers/broken/json", 500, R"({"message":"boom"})");
  DockerClient client(server.socket_path());

  auto found = client.inspect_container("ocudu-cu");
  EXPECT_EQ(InspectStatus::FOUND, found.status);
  EXPECT_EQ("abc", found.container["Id"].get<std::string>());
  EXPECT_EQ(InspectStatus::NOT_FOUND,
            client.inspect_container("ocudu-du").status);
  EXPECT_EQ(InspectStatus::ERROR, client.inspect_container("broken").status);
}

TEST(DockerClientTest, UnreachableSocketFailsSoftly) {
  DockerClient client("/tmp/gnbd_test_no_such_dir/docker.sock");
  nlohmann::json body;
  EXPECT_FALSE(client.ping());
  EXPECT_FALSE(client.version(&body));
  EXPECT_FALSE(client.list_containers({"ocudu-cu"}, &body));
  EXPECT_EQ(InspectStatus::ERROR, client.inspect_container("ocudu-cu").status);
}

TEST(DockerClientTest, InvalidJsonBodyIsAnError) {
  FakeDockerServer server;
  server.respond("/version", 200, "not json");
  DockerClient client(server.socket_path());
  nlohmann::json version;
  EXPECT_FALSE(client.version(&version));
}

TEST(DockerClientTest, ParseHttpResponse) {
  HttpResponse parsed;
  ASSERT_TRUE(
      parse_http_response("HTTP/1.0 200 OK\r\nA: b\r\n\r\nbody", &parsed));
  EXPECT_EQ(200, parsed.status);
  EXPECT_EQ("body", parsed.body);
  EXPECT_FALSE(parse_http_response("HTTP/1.0 200 OK\r\nno end", &parsed));
  EXPECT_FALSE(parse_http_response("garbage\r\n\r\n", &parsed));
}

TEST(DockerClientTest, UrlEncode) {
  EXPECT_EQ("a-b_c.d~e", url_encode("a-b_c.d~e"));
  EXPECT_EQ("%7B%22x%22%3A%5B%22%5E%2Fy%24%22%5D%7D",
            url_encode(R"({"x":["^/y$"]})"));
}

}  // namespace lte
}  // namespace magma
