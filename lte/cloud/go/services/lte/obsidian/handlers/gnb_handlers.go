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

package handlers

import (
	"context"
	"net/http"
	"sort"

	"github.com/go-openapi/swag"
	"github.com/labstack/echo/v4"

	"magma/lte/cloud/go/lte"
	"magma/lte/cloud/go/serdes"
	lte_models "magma/lte/cloud/go/services/lte/obsidian/models"
	"magma/orc8r/cloud/go/orc8r"
	"magma/orc8r/cloud/go/services/configurator"
	"magma/orc8r/cloud/go/services/obsidian"
	"magma/orc8r/cloud/go/services/orchestrator/obsidian/handlers"
	"magma/orc8r/cloud/go/services/state"
	"magma/orc8r/cloud/go/storage"
	"magma/orc8r/lib/go/merrors"
)

func getGatewayGnbConfig(c echo.Context) error {
	networkID, gatewayID, nerr := obsidian.GetNetworkAndGatewayIDs(c)
	if nerr != nil {
		return nerr
	}

	config, err := configurator.LoadEntityConfig(c.Request().Context(), networkID, lte.GnbGatewayEntityType, gatewayID, serdes.Entity)
	if err == merrors.ErrNotFound {
		return obsidian.MakeHTTPError(err, http.StatusNotFound)
	} else if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}
	return c.JSON(http.StatusOK, config)
}

// updateGatewayGnbConfig upserts the gnb_gateway entity, because a RAN host
// gateway is registered without one, and links it to the magmad gateway so it
// lands in the gateway's entity graph for the mconfig builder.
func updateGatewayGnbConfig(c echo.Context) error {
	networkID, gatewayID, nerr := obsidian.GetNetworkAndGatewayIDs(c)
	if nerr != nil {
		return nerr
	}
	payload, nerr := handlers.GetAndValidatePayload(c, &lte_models.GatewayGnbConfigs{})
	if nerr != nil {
		return nerr
	}
	config := payload.(*lte_models.GatewayGnbConfigs)

	reqCtx := c.Request().Context()
	magmadGateway, err := configurator.LoadEntity(
		reqCtx, networkID, orc8r.MagmadGatewayType, gatewayID,
		configurator.EntityLoadCriteria{LoadAssocsFromThis: true},
		serdes.Entity,
	)
	if err == merrors.ErrNotFound {
		return obsidian.MakeHTTPError(err, http.StatusNotFound)
	} else if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}

	gnbTK := storage.TK{Type: lte.GnbGatewayEntityType, Key: gatewayID}
	exists, err := configurator.DoesEntityExist(reqCtx, networkID, gnbTK.Type, gnbTK.Key)
	if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}

	var writes []configurator.EntityWriteOperation
	if exists {
		writes = append(writes, configurator.EntityUpdateCriteria{Type: gnbTK.Type, Key: gnbTK.Key, NewConfig: config})
	} else {
		writes = append(writes, configurator.NetworkEntity{Type: gnbTK.Type, Key: gnbTK.Key, Config: config})
	}
	if len(magmadGateway.Associations.Filter(lte.GnbGatewayEntityType)) == 0 {
		writes = append(writes, configurator.EntityUpdateCriteria{
			Type:              orc8r.MagmadGatewayType,
			Key:               gatewayID,
			AssociationsToAdd: storage.TKs{gnbTK},
		})
	}

	if err := configurator.WriteEntities(reqCtx, networkID, writes, serdes.Entity); err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}
	return c.NoContent(http.StatusNoContent)
}

// listGnbComponentStates returns the gnb_component states reported by the
// gateway's own hardware ID, so other gateways' components never leak in.
// States of components no longer in the gateway's gnb config are skipped:
// Orc8r keeps a state until it is overwritten, so a removed component would
// otherwise be listed forever with its last reported state.
func listGnbComponentStates(c echo.Context) error {
	networkID, gatewayID, nerr := obsidian.GetNetworkAndGatewayIDs(c)
	if nerr != nil {
		return nerr
	}

	reqCtx := c.Request().Context()
	magmadGateway, err := configurator.LoadEntity(reqCtx, networkID, orc8r.MagmadGatewayType, gatewayID, configurator.EntityLoadCriteria{}, serdes.Entity)
	if err == merrors.ErrNotFound {
		return obsidian.MakeHTTPError(err, http.StatusNotFound)
	} else if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}

	ret := lte_models.GnbComponentStates{}
	configured, err := configuredGnbContainerNames(reqCtx, networkID, gatewayID)
	if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}
	if magmadGateway.PhysicalID == "" || len(configured) == 0 {
		return c.JSON(http.StatusOK, ret)
	}

	states, err := state.SearchStates(reqCtx, networkID, []string{lte.GnbComponentStateType}, nil, nil, serdes.State)
	if err != nil {
		return obsidian.MakeHTTPError(err, http.StatusInternalServerError)
	}

	for _, st := range states {
		if st.ReporterID != magmadGateway.PhysicalID {
			continue
		}
		componentState := st.ReportedState.(*lte_models.GnbComponentState)
		if !configured[swag.StringValue(componentState.ContainerName)] {
			continue
		}
		componentState.TimeReported = st.TimeMs
		ret = append(ret, componentState)
	}
	sort.Slice(ret, func(i, j int) bool {
		return swag.StringValue(ret[i].ContainerName) < swag.StringValue(ret[j].ContainerName)
	})
	return c.JSON(http.StatusOK, ret)
}

func configuredGnbContainerNames(ctx context.Context, networkID, gatewayID string) (map[string]bool, error) {
	config, err := configurator.LoadEntityConfig(ctx, networkID, lte.GnbGatewayEntityType, gatewayID, serdes.Entity)
	if err == merrors.ErrNotFound {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	names := map[string]bool{}
	if gnbConfig, ok := config.(*lte_models.GatewayGnbConfigs); ok && gnbConfig != nil {
		for _, component := range gnbConfig.Components {
			names[swag.StringValue(component.ContainerName)] = true
		}
	}
	return names, nil
}
