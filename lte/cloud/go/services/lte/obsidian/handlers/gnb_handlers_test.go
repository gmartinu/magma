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

package handlers_test

import (
	"context"
	"testing"
	"time"

	"github.com/go-openapi/swag"
	"github.com/labstack/echo/v4"
	"github.com/stretchr/testify/assert"

	"magma/lte/cloud/go/lte"
	"magma/lte/cloud/go/serdes"
	"magma/lte/cloud/go/services/lte/obsidian/handlers"
	lteModels "magma/lte/cloud/go/services/lte/obsidian/models"
	"magma/orc8r/cloud/go/clock"
	"magma/orc8r/cloud/go/orc8r"
	"magma/orc8r/cloud/go/serde"
	"magma/orc8r/cloud/go/services/configurator"
	configuratorTestInit "magma/orc8r/cloud/go/services/configurator/test_init"
	deviceTestInit "magma/orc8r/cloud/go/services/device/test_init"
	"magma/orc8r/cloud/go/services/obsidian"
	"magma/orc8r/cloud/go/services/obsidian/tests"
	"magma/orc8r/cloud/go/services/state"
	stateTestInit "magma/orc8r/cloud/go/services/state/test_init"
	"magma/orc8r/cloud/go/services/state/test_utils"
	"magma/orc8r/cloud/go/storage"
	"magma/orc8r/lib/go/protos"
)

const (
	gnbURL           = "/magma/v1/lte/:network_id/gateways/:gateway_id/gnb"
	gnbComponentsURL = gnbURL + "/components"
)

func newGnbComponent(containerName, role string) *lteModels.GnbComponentConfig {
	return &lteModels.GnbComponentConfig{ContainerName: swag.String(containerName), Role: swag.String(role)}
}

func seedRANHostGateway(t *testing.T, gatewayID, hardwareID string) {
	_, err := configurator.CreateEntity(context.Background(), "n1", configurator.NetworkEntity{
		Type: orc8r.MagmadGatewayType, Key: gatewayID, PhysicalID: hardwareID,
	}, serdes.Entity)
	assert.NoError(t, err)
}

func TestGatewayGnbConfig(t *testing.T) {
	configuratorTestInit.StartTestService(t)
	deviceTestInit.StartTestService(t)
	err := configurator.CreateNetwork(context.Background(), configurator.Network{ID: "n1"}, serdes.Network)
	assert.NoError(t, err)
	seedRANHostGateway(t, "g1", "hw1")

	e := echo.New()
	obsidianHandlers := handlers.GetHandlers()
	getGnb := tests.GetHandlerByPathAndMethod(t, obsidianHandlers, gnbURL, obsidian.GET).HandlerFunc
	putGnb := tests.GetHandlerByPathAndMethod(t, obsidianHandlers, gnbURL, obsidian.PUT).HandlerFunc

	get := func(gatewayID string, status int, expected *lteModels.GatewayGnbConfigs) {
		tc := tests.Test{
			Method:         "GET",
			URL:            gnbURL,
			Handler:        getGnb,
			ParamNames:     []string{"network_id", "gateway_id"},
			ParamValues:    []string{"n1", gatewayID},
			ExpectedStatus: status,
		}
		if expected != nil {
			tc.ExpectedResult = expected
		} else {
			tc.ExpectedError = "Not found"
		}
		tests.RunUnitTest(t, e, tc)
	}
	put := func(gatewayID string, payload *lteModels.GatewayGnbConfigs, status int, errSubstring string) {
		tests.RunUnitTest(t, e, tests.Test{
			Method:                 "PUT",
			URL:                    gnbURL,
			Handler:                putGnb,
			Payload:                payload,
			ParamNames:             []string{"network_id", "gateway_id"},
			ParamValues:            []string{"n1", gatewayID},
			ExpectedStatus:         status,
			ExpectedErrorSubstring: errSubstring,
		})
	}
	assertSingleGnbAssociation := func() {
		gw, err := configurator.LoadEntity(context.Background(), "n1", orc8r.MagmadGatewayType, "g1", configurator.EntityLoadCriteria{LoadAssocsFromThis: true}, serdes.Entity)
		assert.NoError(t, err)
		assert.Equal(t, storage.TKs{{Type: lte.GnbGatewayEntityType, Key: "g1"}}, gw.Associations.Filter(lte.GnbGatewayEntityType))
	}

	get("g1", 404, nil)

	put("g1", &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
		newGnbComponent("ocudu-cu", "cu"), newGnbComponent("ocudu-cu", "du"),
	}}, 400, "duplicate gnb component container_name")
	put("g1", &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
		newGnbComponent("bad name", "cu"),
	}}, 400, "container_name")
	put("g1", &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
		newGnbComponent("ocudu-cu", ""),
	}}, 400, "role")
	put("missing", &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{}}, 404, "Not found")

	created := &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
		newGnbComponent("ocudu-cu", "cu"), newGnbComponent("ocudu-du", "du"),
	}}
	put("g1", created, 204, "")
	get("g1", 200, created)
	assertSingleGnbAssociation()

	updated := &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
		newGnbComponent("ocudu-gnb", "gnb"),
	}}
	put("g1", updated, 204, "")
	get("g1", 200, updated)
	assertSingleGnbAssociation()
}

func TestListGnbComponentStates(t *testing.T) {
	configuratorTestInit.StartTestService(t)
	deviceTestInit.StartTestService(t)
	stateTestInit.StartTestService(t)
	err := configurator.CreateNetwork(context.Background(), configurator.Network{ID: "n1"}, serdes.Network)
	assert.NoError(t, err)
	seedRANHostGateway(t, "g1", "hw1")
	seedRANHostGateway(t, "g2", "hw2")

	e := echo.New()
	listComponents := tests.GetHandlerByPathAndMethod(t, handlers.GetHandlers(), gnbComponentsURL, obsidian.GET).HandlerFunc
	list := func(gatewayID string, status int, expected interface{}) {
		tc := tests.Test{
			Method:         "GET",
			URL:            gnbComponentsURL,
			Handler:        listComponents,
			ParamNames:     []string{"network_id", "gateway_id"},
			ParamValues:    []string{"n1", gatewayID},
			ExpectedStatus: status,
		}
		if expected != nil {
			tc.ExpectedResult = tests.JSONMarshaler(expected)
		} else {
			tc.ExpectedError = "Not found"
		}
		tests.RunUnitTest(t, e, tc)
	}

	list("missing", 404, nil)
	list("g1", 200, lteModels.GnbComponentStates{})

	for _, gatewayID := range []string{"g1", "g2"} {
		_, err = configurator.CreateEntity(context.Background(), "n1", configurator.NetworkEntity{
			Type: lte.GnbGatewayEntityType, Key: gatewayID,
			Config: &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{
				newGnbComponent("ocudu-cu", "cu"), newGnbComponent("ocudu-du", "du"),
			}},
		}, serdes.Entity)
		assert.NoError(t, err)
	}

	clock.SetAndFreezeClock(t, time.Unix(1000000, 0))
	defer clock.UnfreezeClock(t)
	du := &lteModels.GnbComponentState{
		ContainerName: swag.String("ocudu-du"), Role: swag.String("du"), State: swag.String("exited"),
		ContainerID: "def", Image: "ocudu:dev", ExitCode: 137, RestartCount: 2, StartedAt: "2026-12-18T10:00:00Z",
	}
	cu := &lteModels.GnbComponentState{
		ContainerName: swag.String("ocudu-cu"), Role: swag.String("cu"), State: swag.String("running"),
		ContainerID: "abc", Image: "ocudu:dev", StartedAt: "2026-12-18T10:00:00Z",
	}
	otherGateway := &lteModels.GnbComponentState{
		ContainerName: swag.String("ocudu-cu"), Role: swag.String("cu"), State: swag.String("missing"),
	}
	removedFromConfig := &lteModels.GnbComponentState{
		ContainerName: swag.String("ocudu-old"), Role: swag.String("du"), State: swag.String("running"),
	}
	reportGnbComponentStates(t, "hw1", du, cu, removedFromConfig)
	reportGnbComponentStates(t, "hw2", otherGateway)

	timeReported := uint64(time.Unix(1000000, 0).UnixNano() / int64(time.Millisecond))
	cu.TimeReported, du.TimeReported, otherGateway.TimeReported = timeReported, timeReported, timeReported
	list("g1", 200, lteModels.GnbComponentStates{cu, du})
	list("g2", 200, lteModels.GnbComponentStates{otherGateway})
}

func TestDeleteRANHostGateway(t *testing.T) {
	configuratorTestInit.StartTestService(t)
	deviceTestInit.StartTestService(t)
	err := configurator.CreateNetwork(context.Background(), configurator.Network{ID: "n1"}, serdes.Network)
	assert.NoError(t, err)
	_, err = configurator.CreateEntities(context.Background(), "n1", []configurator.NetworkEntity{
		{
			Type: lte.GnbGatewayEntityType, Key: "g1",
			Config: &lteModels.GatewayGnbConfigs{Components: []*lteModels.GnbComponentConfig{newGnbComponent("ocudu-cu", "cu")}},
		},
		{
			Type: orc8r.MagmadGatewayType, Key: "g1",
			Associations: storage.TKs{{Type: lte.GnbGatewayEntityType, Key: "g1"}},
		},
	}, serdes.Entity)
	assert.NoError(t, err)

	e := echo.New()
	deleteGateway := tests.GetHandlerByPathAndMethod(t, handlers.GetHandlers(), "/magma/v1/lte/:network_id/gateways/:gateway_id", obsidian.DELETE).HandlerFunc
	tests.RunUnitTest(t, e, tests.Test{
		Method:         "DELETE",
		URL:            "/magma/v1/lte/:network_id/gateways/:gateway_id",
		Handler:        deleteGateway,
		ParamNames:     []string{"network_id", "gateway_id"},
		ParamValues:    []string{"n1", "g1"},
		ExpectedStatus: 204,
	})

	actualEnts, _, err := configurator.LoadEntities(context.Background(), "n1", nil, nil, nil, storage.TKs{
		{Type: orc8r.MagmadGatewayType, Key: "g1"},
		{Type: lte.GnbGatewayEntityType, Key: "g1"},
	}, configurator.EntityLoadCriteria{}, serdes.Entity)
	assert.NoError(t, err)
	assert.Empty(t, actualEnts)
}

func reportGnbComponentStates(t *testing.T, hardwareID string, componentStates ...*lteModels.GnbComponentState) {
	client, err := state.GetStateClient()
	assert.NoError(t, err)

	var states []*protos.State
	for _, componentState := range componentStates {
		serialized, err := serde.Serialize(componentState, lte.GnbComponentStateType, serdes.State)
		assert.NoError(t, err)
		states = append(states, &protos.State{
			Type:     lte.GnbComponentStateType,
			DeviceID: hardwareID + "/" + swag.StringValue(componentState.ContainerName),
			Value:    serialized,
		})
	}
	ctx := test_utils.GetContextWithCertificate(t, hardwareID)
	_, err = client.ReportStates(ctx, &protos.ReportStatesRequest{States: states})
	assert.NoError(t, err)
}
