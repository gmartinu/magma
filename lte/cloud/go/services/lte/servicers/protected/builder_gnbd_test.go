/*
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

package servicers_test

import (
	"testing"

	"github.com/go-openapi/swag"
	"github.com/golang/protobuf/proto"
	"github.com/stretchr/testify/assert"

	"magma/lte/cloud/go/lte"
	lte_mconfig "magma/lte/cloud/go/protos/mconfig"
	lte_models "magma/lte/cloud/go/services/lte/obsidian/models"
	lte_test_init "magma/lte/cloud/go/services/lte/test_init"
	"magma/orc8r/cloud/go/orc8r"
	"magma/orc8r/cloud/go/services/configurator"
	"magma/orc8r/cloud/go/storage"
	"magma/orc8r/cloud/go/test_utils"
	"magma/orc8r/lib/go/protos"
)

func newGnbGatewayGraph(withCellular bool) configurator.EntityGraph {
	gw := configurator.NetworkEntity{Type: orc8r.MagmadGatewayType, Key: "gw1"}
	gnbGW := configurator.NetworkEntity{
		Type: lte.GnbGatewayEntityType, Key: "gw1",
		Config: &lte_models.GatewayGnbConfigs{Components: []*lte_models.GnbComponentConfig{
			{ContainerName: swag.String("ocudu-cu"), Role: swag.String("cu")},
			{ContainerName: swag.String("ocudu-du"), Role: swag.String("du")},
		}},
		ParentAssociations: storage.TKs{gw.GetTK()},
	}
	graph := configurator.EntityGraph{
		Entities: []configurator.NetworkEntity{gw, gnbGW},
		Edges:    []configurator.GraphEdge{{From: gw.GetTK(), To: gnbGW.GetTK()}},
	}
	if withCellular {
		cellGW := configurator.NetworkEntity{
			Type: lte.CellularGatewayEntityType, Key: "gw1",
			Config:             newDefaultGatewayConfig(),
			ParentAssociations: storage.TKs{gw.GetTK()},
		}
		graph.Entities = append(graph.Entities, cellGW)
		graph.Edges = append(graph.Edges, configurator.GraphEdge{From: gw.GetTK(), To: cellGW.GetTK()})
	}
	return graph
}

var expectedGnbD = &lte_mconfig.GnbD{
	LogLevel: protos.LogLevel_INFO,
	Components: []*lte_mconfig.GnbD_Component{
		{ContainerName: "ocudu-cu", Role: "cu"},
		{ContainerName: "ocudu-du", Role: "du"},
	},
}

func TestBuilder_Build_GnbOnlyGateway(t *testing.T) {
	lte_test_init.StartTestService(t)

	nw := configurator.Network{
		ID:      "n1",
		Configs: map[string]interface{}{lte.CellularNetworkConfigType: lte_models.NewDefaultTDDNetworkConfig()},
	}
	graph := newGnbGatewayGraph(false)
	actual, err := buildNonFederated(&nw, &graph, "gw1")
	assert.NoError(t, err)
	test_utils.AssertMapsEqual(t, map[string]proto.Message{"gnbd": expectedGnbD}, actual)

	nwWithoutCellular := configurator.Network{ID: "n2", Configs: map[string]interface{}{}}
	actual, err = buildNonFederated(&nwWithoutCellular, &graph, "gw1")
	assert.NoError(t, err)
	test_utils.AssertMapsEqual(t, map[string]proto.Message{"gnbd": expectedGnbD}, actual)
}

func TestBuilder_Build_GnbAndCellularGateway(t *testing.T) {
	lte_test_init.StartTestService(t)

	nw := configurator.Network{
		ID:      "n1",
		Configs: map[string]interface{}{lte.CellularNetworkConfigType: lte_models.NewDefaultTDDNetworkConfig()},
	}
	graph := newGnbGatewayGraph(true)
	actual, err := buildNonFederated(&nw, &graph, "gw1")
	assert.NoError(t, err)
	test_utils.AssertMessagesEqual(t, expectedGnbD, actual["gnbd"])
	assert.Contains(t, actual, "mme")
}

func TestBuilder_Build_NoGnbGateway(t *testing.T) {
	lte_test_init.StartTestService(t)

	nw := configurator.Network{ID: "n1", Configs: map[string]interface{}{}}
	gw := configurator.NetworkEntity{Type: orc8r.MagmadGatewayType, Key: "gw1"}
	graph := configurator.EntityGraph{Entities: []configurator.NetworkEntity{gw}}
	actual, err := buildNonFederated(&nw, &graph, "gw1")
	assert.NoError(t, err)
	assert.Empty(t, actual)
}
