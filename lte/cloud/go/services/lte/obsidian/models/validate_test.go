/*
 * Copyright 2020 The Magma Authors.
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

package models

import (
	"context"
	"testing"

	"github.com/go-openapi/swag"
	"github.com/stretchr/testify/assert"
)

func TestGatewayNonEpsConfigs_ValidateModel(t *testing.T) {
	testCases := []struct {
		cfg           *GatewayNonEpsConfigs
		expectedError string
	}{
		// Don't validate if service control is off
		{
			cfg: &GatewayNonEpsConfigs{
				NonEpsServiceControl: swag.Uint32(0),
			},
			expectedError: "",
		},

		// Validate if service control is on
		{
			cfg: &GatewayNonEpsConfigs{
				NonEpsServiceControl: swag.Uint32(1),
			},
			expectedError: "validation failure list:\n" +
				"arfcn_2g in body is required\n" +
				"csfb_mcc in body is required\n" +
				"csfb_mnc in body is required\n" +
				"csfb_rat in body is required\n" +
				"lac in body is required",
		},

		// Happy path
		{
			cfg: &GatewayNonEpsConfigs{
				NonEpsServiceControl: swag.Uint32(2),
				Lac:                  swag.Uint32(1),
				CsfbRat:              swag.Uint32(1),
				CsfbMcc:              "001",
				CsfbMnc:              "01",
				Arfcn2g:              []uint32{1},
			},
			expectedError: "",
		},
	}

	for _, tc := range testCases {
		err := tc.cfg.ValidateModel(context.Background())
		if err == nil {
			assert.Equal(t, "", tc.expectedError)
		} else {
			assert.Equal(t, err.Error(), tc.expectedError)
		}
	}
}

func TestGatewayGnbConfigs_ValidateModel(t *testing.T) {
	component := func(name, role string) *GnbComponentConfig {
		return &GnbComponentConfig{ContainerName: swag.String(name), Role: swag.String(role)}
	}
	testCases := []struct {
		name          string
		cfg           *GatewayGnbConfigs
		expectedError string
	}{
		{name: "empty list", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{}}},
		{name: "valid", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{component("ocudu-cu", "cu"), component("ocudu_du.1", "du")}}},
		{name: "missing components", cfg: &GatewayGnbConfigs{}, expectedError: "components in body is required"},
		{name: "null component", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{nil}}, expectedError: "gnb component must not be null"},
		{name: "duplicate name", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{component("ocudu-cu", "cu"), component("ocudu-cu", "du")}}, expectedError: `duplicate gnb component container_name "ocudu-cu"`},
		{name: "invalid name", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{component("-cu", "cu")}}, expectedError: "container_name"},
		{name: "empty role", cfg: &GatewayGnbConfigs{Components: []*GnbComponentConfig{component("ocudu-cu", "")}}, expectedError: "role"},
	}
	for _, tc := range testCases {
		t.Run(tc.name, func(t *testing.T) {
			err := tc.cfg.ValidateModel(context.Background())
			if tc.expectedError == "" {
				assert.NoError(t, err)
			} else {
				assert.ErrorContains(t, err, tc.expectedError)
			}
		})
	}
}
