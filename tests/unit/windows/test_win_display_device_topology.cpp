// system includes
#include <future>

// local includes
#include "display_device/retry_scheduler.h"
#include "display_device/windows/settings_manager.h"
#include "display_device/windows/settings_utils.h"
#include "display_device/windows/win_api_layer.h"
#include "display_device/windows/win_api_recovery.h"
#include "display_device/windows/win_api_utils.h"
#include "display_device/windows/win_display_device.h"
#include "fixtures/fixtures.h"
#include "fixtures/mock_audio_context.h"
#include "fixtures/mock_settings_persistence.h"
#include "utils/comparison.h"
#include "utils/guards.h"
#include "utils/helpers.h"
#include "utils/mock_win_api_layer.h"

namespace {
  // Convenience keywords for GMock
  using ::testing::_;
  using ::testing::InSequence;
  using ::testing::Return;
  using ::testing::StrictMock;

  // Test fixture(s) for this file
  class WinDisplayDeviceTopology: public BaseTest {
  public:
    bool isSystemTest() const override {
      return true;
    }

    std::shared_ptr<display_device::WinApiLayer> m_layer {std::make_shared<display_device::WinApiLayer>()};
    display_device::WinDisplayDevice m_win_dd {m_layer};
  };

  class WinDisplayDeviceTopologyMocked: public BaseTest {
  public:
    void setupExpectCallFor3ActivePathsAndModes(const display_device::QueryType query_type, InSequence & /* To ensure that sequence is created outside this scope */) {
      EXPECT_CALL(*m_layer, queryDisplayConfig(query_type))
        .Times(1)
        .WillOnce([] {
          display_device::check_display_query_stop();
          return ut_consts::PAM_3_ACTIVE;
        })
        .RetiresOnSaturation();

      for (int i = 1; i <= 3; ++i) {
        EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
          .Times(1)
          .WillOnce(Return("Path" + std::to_string(i)))
          .RetiresOnSaturation();
        EXPECT_CALL(*m_layer, getDeviceId(_))
          .Times(1)
          .WillOnce(Return("DeviceId" + std::to_string(i)))
          .RetiresOnSaturation();
        EXPECT_CALL(*m_layer, getDisplayName(_))
          .Times(1)
          .WillOnce(Return("DisplayName" + std::to_string(i)))
          .RetiresOnSaturation();
      }
    }

    void expectDisplayPaths() {
      EXPECT_CALL(*m_layer, getMonitorDevicePath(_)).WillRepeatedly([](const auto &path) {
        return "Path" + std::to_string(path.sourceInfo.id);
      });
      EXPECT_CALL(*m_layer, getDeviceId(_)).WillRepeatedly([](const auto &path) {
        return "DeviceId" + std::to_string(path.sourceInfo.id);
      });
      EXPECT_CALL(*m_layer, getDisplayName(_)).WillRepeatedly([](const auto &path) {
        return "DisplayName" + std::to_string(path.sourceInfo.id);
      });
    }

    static std::vector<DISPLAYCONFIG_PATH_INFO> getExpectedPathToBeSet() {
      auto path {ut_consts::PAM_3_ACTIVE->m_paths.at(0)};

      display_device::win_utils::setCloneGroupId(path, 0);
      display_device::win_utils::setSourceIndex(path, std::nullopt);
      display_device::win_utils::setTargetIndex(path, std::nullopt);
      display_device::win_utils::setDesktopIndex(path, std::nullopt);
      display_device::win_utils::setActive(path);

      return std::vector<DISPLAYCONFIG_PATH_INFO> {path};
    };

    static std::vector<DISPLAYCONFIG_PATH_INFO> getExpectedFullPathsToBeSet() {
      auto paths {ut_consts::PAM_3_ACTIVE->m_paths};

      for (auto &path : paths) {
        display_device::win_utils::setSourceIndex(path, std::nullopt);
        display_device::win_utils::setTargetIndex(path, std::nullopt);
        display_device::win_utils::setDesktopIndex(path, std::nullopt);
        display_device::win_utils::setCloneGroupId(path, std::nullopt);
        display_device::win_utils::clearActive(path);
      }

      display_device::win_utils::setCloneGroupId(paths.at(0), 0);
      display_device::win_utils::setActive(paths.at(0));

      return paths;
    };

    std::shared_ptr<StrictMock<display_device::MockWinApiLayer>> m_layer {std::make_shared<StrictMock<display_device::MockWinApiLayer>>()};
    display_device::WinDisplayDevice m_win_dd {m_layer};
  };

  // Specialized TEST macro(s) for this test file
#define TEST_F_S(...) DD_MAKE_TEST(TEST_F, WinDisplayDeviceTopology, __VA_ARGS__)
#define TEST_F_S_MOCKED(...) DD_MAKE_TEST(TEST_F, WinDisplayDeviceTopologyMocked, __VA_ARGS__)

}  // namespace

TEST_F_S(GetCurrentTopology) {
  const auto active_devices {m_layer->queryDisplayConfig(display_device::QueryType::Active)};
  ASSERT_TRUE(active_devices);

  if (active_devices->m_paths.empty()) {
    GTEST_SKIP_("No active devices are available in the system.");
  }

  std::set<std::string> expected_devices;
  for (const auto &path : active_devices->m_paths) {
    const auto device_id {m_layer->getDeviceId(path)};
    EXPECT_FALSE(device_id.empty());
    EXPECT_TRUE(expected_devices.insert(device_id).second);
  }

  // It is enough to check whether the topology contains expected ids - others test cases check the structure.
  EXPECT_EQ(display_device::win_utils::flattenTopology(m_win_dd.getCurrentTopology()), expected_devices);
}

TEST_F_S(SetCurrentTopology, ExtendedTopology) {
  const auto available_devices {getAvailableDevices(*m_layer, false)};
  ASSERT_TRUE(available_devices);

  if (available_devices->size() < 2) {
    GTEST_SKIP_("Not enough devices are available in the system.");
  }

  const auto cleanup_guard {makeTopologyGuard(m_win_dd)};

  // We are changing to a single device to ensure that we are not in the "final" state
  const display_device::ActiveTopology single_device_topology {{available_devices->at(0)}};
  ASSERT_TRUE(m_win_dd.setTopology(single_device_topology));

  // We are limiting ourselves to 3 devices only to avoid GPU limitation issues (even if very unlikely)
  display_device::ActiveTopology multiple_device_topology {{available_devices->at(0)}, {available_devices->at(1)}};
  if (available_devices->size() > 2) {
    multiple_device_topology.push_back({available_devices->at(2)});
  }
  ASSERT_TRUE(m_win_dd.setTopology(multiple_device_topology));
}

TEST_F_S(SetCurrentTopology, DuplicatedTopology) {
  const auto available_devices {getAvailableDevices(*m_layer, false)};
  ASSERT_TRUE(available_devices);

  if (available_devices->size() < 2) {
    GTEST_SKIP_("Not enough devices are available in the system.");
  }

  const auto cleanup_guard {makeTopologyGuard(m_win_dd)};

  // We are changing to a single device to ensure that we are not in the "final" state
  const display_device::ActiveTopology single_device_topology {{available_devices->at(0)}};
  ASSERT_TRUE(m_win_dd.setTopology(single_device_topology));

  display_device::ActiveTopology multiple_device_topology {{available_devices->at(0), available_devices->at(1)}};
  ASSERT_TRUE(m_win_dd.setTopology(multiple_device_topology));
}

TEST_F_S(SetCurrentTopology, MixedTopology) {
  const auto available_devices {getAvailableDevices(*m_layer, false)};
  ASSERT_TRUE(available_devices);

  if (available_devices->size() < 3) {
    GTEST_SKIP_("Not enough devices are available in the system.");
  }

  const auto cleanup_guard {makeTopologyGuard(m_win_dd)};

  // We are changing to a single device to ensure that we are not in the "final" state
  const display_device::ActiveTopology single_device_topology {{available_devices->at(0)}};
  ASSERT_TRUE(m_win_dd.setTopology(single_device_topology));

  display_device::ActiveTopology multiple_device_topology {{available_devices->at(0), available_devices->at(1)}, {available_devices->at(2)}};
  ASSERT_TRUE(m_win_dd.setTopology(multiple_device_topology));
}

TEST_F_S_MOCKED(GetCurrentTopology, ExtendedDisplaysOnly) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);

  const display_device::ActiveTopology expected_topology {{"DeviceId1"}, {"DeviceId2"}, {"DeviceId3"}};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(GetCurrentTopology, ExtendedAndDuplicatedDisplays) {
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(4)
    .WillRepeatedly(Return("PathX"));
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(4)
    .WillRepeatedly(Return("DisplayNameX"));
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(4)
    .WillOnce(Return("DeviceId1"))
    .WillOnce(Return("DeviceId2"))
    .WillOnce(Return("DeviceId3"))
    .WillOnce(Return("DeviceId4"));
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_4_ACTIVE_WITH_2_DUPLICATES));

  const display_device::ActiveTopology expected_topology {{"DeviceId1"}, {"DeviceId2", "DeviceId3"}, {"DeviceId4"}};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(GetCurrentTopology, PathsContainingInvalidIndexes) {
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(1)
    .WillRepeatedly(Return("PathX"));
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(1)
    .WillRepeatedly(Return("DisplayNameX"));
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(1)
    .WillOnce(Return("DeviceId1"));
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_3_ACTIVE_WITH_INVALID_MODE_IDX));

  const display_device::ActiveTopology expected_topology {};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(GetCurrentTopology, TransientDisplayIssues) {
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(3)
    .WillRepeatedly(Return("PathX"));
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(3)
    .WillOnce(Return("DisplayName1"))
    .WillOnce(Return(""))  // The display name does not exist for some reason, but it was still reported as active
    .WillOnce(Return("DisplayName2"));
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(3)
    .WillOnce(Return("DeviceId1"))
    .WillOnce(Return("DeviceId2"))
    .WillOnce(Return("DeviceId3"));
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_3_ACTIVE));

  const display_device::ActiveTopology expected_topology {{"DeviceId1"}, {"DeviceId3"}};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(GetCurrentTopology, EmptyDeviceList) {
  EXPECT_CALL(*m_layer, queryDisplayConfig(_))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_EMPTY));

  const display_device::ActiveTopology expected_topology {};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(GetCurrentTopology, NullDeviceList) {
  EXPECT_CALL(*m_layer, queryDisplayConfig(_))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_NULL));

  const display_device::ActiveTopology expected_topology {};
  EXPECT_EQ(m_win_dd.getCurrentTopology(), expected_topology);
}

TEST_F_S_MOCKED(IsTopologyValid) {
  EXPECT_EQ(m_win_dd.isTopologyValid({/* no groups */}), false);
  EXPECT_EQ(m_win_dd.isTopologyValid({{/* empty group */}}), false);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1"}, {"ID_2"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1", "ID_2"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1", "ID_1"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1"}, {"ID_1"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1", "ID_2", "ID_3"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyValid({{"ID_1"}, {"ID_2"}, {"ID_3"}, {"ID_4"}, {"ID_5"}}), true);
}

TEST_F_S_MOCKED(isTopologyTheSame) {
  EXPECT_EQ(m_win_dd.isTopologyTheSame({/* no groups */}, {/* no groups */}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{/* empty group */}}, {{/* empty group */}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{/* empty group */}}, {{/* empty group */}, {/* empty group */}}), false);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1"}}, {{"ID_1"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1"}}, {{"ID_1"}, {"ID_2"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1"}, {"ID_2"}}, {{"ID_1"}, {"ID_2"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1"}, {"ID_2"}}, {{"ID_2"}, {"ID_1"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1"}, {"ID_2"}}, {{"ID_1", "ID_2"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1", "ID_2"}}, {{"ID_1", "ID_2"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1", "ID_2"}}, {{"ID_2", "ID_1"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1", "ID_2"}}, {{"ID_2", "ID_1"}, {"ID_3"}}), false);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_1", "ID_2"}, {"ID_3"}}, {{"ID_2", "ID_1"}, {"ID_3"}}), true);
  EXPECT_EQ(m_win_dd.isTopologyTheSame({{"ID_3"}, {"ID_1", "ID_2"}}, {{"ID_2", "ID_1"}, {"ID_3"}}), true);
}

TEST_F_S_MOCKED(SetCurrentTopology) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  auto expected_path {ut_consts::PAM_3_ACTIVE->m_paths.at(0)};
  display_device::win_utils::setCloneGroupId(expected_path, 0);
  display_device::win_utils::setSourceIndex(expected_path, std::nullopt);
  display_device::win_utils::setTargetIndex(expected_path, std::nullopt);
  display_device::win_utils::setDesktopIndex(expected_path, std::nullopt);
  display_device::win_utils::setActive(expected_path);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(std::vector<DISPLAYCONFIG_PATH_INFO> {expected_path}, std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_SUCCESS));

  // Report only 1 active device
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(display_device::PathAndModeData {{ut_consts::PAM_3_ACTIVE->m_paths.at(0)}, {ut_consts::PAM_3_ACTIVE->m_modes.at(0)}}))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(1)
    .WillOnce(Return("Path1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(1)
    .WillOnce(Return("DeviceId1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(1)
    .WillOnce(Return("DisplayName1"))
    .RetiresOnSaturation();

  EXPECT_TRUE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, InvalidTopologyProvided) {
  EXPECT_FALSE(m_win_dd.setTopology({}));
}

TEST_F_S_MOCKED(SetCurrentTopology, FailedToGetCurrentTopology) {
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_NULL));

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, CurrentTopologyIsTheSame) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);

  const display_device::ActiveTopology current_topology {{"DeviceId1"}, {"DeviceId2"}, {"DeviceId3"}};
  EXPECT_TRUE(m_win_dd.setTopology(current_topology));
}

TEST_F_S_MOCKED(SetCurrentTopology, FailedToQueryForAllDevices) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::All))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_NULL));

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, DevicePathsAreNoLongerAvailable) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::All))
    .Times(1)
    .WillOnce(Return(ut_consts::PAM_EMPTY));

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, FailedToMakePathSourceData) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceIdUnknown"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, WindowsDoesNotKnowAboutTheTopology, FallbackDoesNotSaveToDatabase) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_GEN_FAILURE));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_GEN_FAILURE))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  // Windows chooses best modes for this temporary topology because the paths have no mode indexes.
  expected_flags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_VIRTUAL_MODE_AWARE;
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedFullPathsToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_GEN_FAILURE));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_GEN_FAILURE))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, InvalidParameter, FallbackDoesNotSaveToDatabase) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_INVALID_PARAMETER));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_INVALID_PARAMETER))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  // Windows chooses best modes for this temporary topology because the paths have no mode indexes.
  expected_flags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_VIRTUAL_MODE_AWARE;
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedFullPathsToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_INVALID_PARAMETER));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_INVALID_PARAMETER))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, WindowsDoesNotKnowAboutTheTopology, FallbackSucceedsWithoutSavingToDatabase) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_GEN_FAILURE));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_GEN_FAILURE))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  // Windows chooses best modes for this temporary topology because the paths have no mode indexes.
  expected_flags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_VIRTUAL_MODE_AWARE;
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedFullPathsToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_SUCCESS));

  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(display_device::PathAndModeData {{ut_consts::PAM_3_ACTIVE->m_paths.at(0)}, {ut_consts::PAM_3_ACTIVE->m_modes.at(0)}}))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(1)
    .WillOnce(Return("Path1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(1)
    .WillOnce(Return("DeviceId1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(1)
    .WillOnce(Return("DisplayName1"))
    .RetiresOnSaturation();

  EXPECT_TRUE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, InvalidParameter, FallbackSucceedsWithoutSavingToDatabase) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_INVALID_PARAMETER));

  EXPECT_CALL(*m_layer, getErrorString(ERROR_INVALID_PARAMETER))
    .Times(1)
    .WillRepeatedly(Return("ErrorDesc"));

  expected_flags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_VIRTUAL_MODE_AWARE;
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedFullPathsToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_SUCCESS));

  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce(Return(display_device::PathAndModeData {{ut_consts::PAM_3_ACTIVE->m_paths.at(0)}, {ut_consts::PAM_3_ACTIVE->m_modes.at(0)}}))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getMonitorDevicePath(_))
    .Times(1)
    .WillOnce(Return("Path1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDeviceId(_))
    .Times(1)
    .WillOnce(Return("DeviceId1"))
    .RetiresOnSaturation();
  EXPECT_CALL(*m_layer, getDisplayName(_))
    .Times(1)
    .WillOnce(Return("DisplayName1"))
    .RetiresOnSaturation();

  EXPECT_TRUE(m_win_dd.setTopology({{"DeviceId1"}}));
}

TEST_F_S_MOCKED(SetCurrentTopology, StopDuringVerificationStillRestoresTopology) {
  bool stopped {false};
  const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
    display_device::DisplayRecoveryBehavior::Skip,
    {.stopped = [&stopped] { return stopped; }, .wait_for_stop = {}}
  };
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_SUCCESS));

  // The verification query fails and the stop stays active during the restore.
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .Times(1)
    .WillOnce([&stopped] {
      stopped = true;
      display_device::check_display_query_stop();
      return ut_consts::PAM_NULL;
    });

  expected_flags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE | SDC_VIRTUAL_MODE_AWARE;
  EXPECT_CALL(*m_layer, setDisplayConfig(ut_consts::PAM_3_ACTIVE->m_paths, ut_consts::PAM_3_ACTIVE->m_modes, expected_flags))
    .Times(1)
    .WillOnce([](const auto &, const auto &, auto) {
      display_device::check_display_query_stop();
      return ERROR_SUCCESS;
    });

  EXPECT_FALSE(m_win_dd.setTopology({{"DeviceId1"}}));
  EXPECT_THROW(display_device::check_display_query_stop(), display_device::DisplayQueryStopped);
}

TEST_F_S_MOCKED(TopologyGuardFn, AllowsRollbackQueryDespitePendingStop) {
  const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
    display_device::DisplayRecoveryBehavior::Skip,
    {.stopped = [] { return true; }, .wait_for_stop = {}}
  };
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);

  const auto restore_topology {display_device::win_utils::topologyGuardFn(m_win_dd, {{"DeviceId1"}, {"DeviceId2"}, {"DeviceId3"}})};
  EXPECT_NO_THROW(restore_topology());
  EXPECT_THROW(display_device::check_display_query_stop(), display_device::DisplayQueryStopped);
}

TEST_F_S_MOCKED(ApplySettings, StopDuringInitialEnumerationSkipsTopologyRollback) {
  bool stopped {false};
  const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
    display_device::DisplayRecoveryBehavior::Skip,
    {.stopped = [&stopped] { return stopped; }, .wait_for_stop = {}}
  };
  const auto device {std::make_shared<display_device::WinDisplayDevice>(m_layer)};
  display_device::SettingsManager manager {
    device, nullptr, std::make_unique<display_device::PersistentState>(nullptr), {}
  };

  InSequence sequence;
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, SDC_VALIDATE | SDC_USE_DATABASE_CURRENT))
    .WillOnce(Return(ERROR_SUCCESS));
  EXPECT_CALL(*m_layer, getErrorString(ERROR_SUCCESS))
    .Times(::testing::AtMost(1))
    .WillRepeatedly(Return("Success"));
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);

  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::All))
    .WillOnce([&stopped]() -> std::optional<display_device::PathAndModeData> {
      stopped = true;
      display_device::check_display_query_stop();
      return ut_consts::PAM_NULL;
    });

  EXPECT_THROW(static_cast<void>(manager.applySettings({})), display_device::DisplayQueryStopped);
  EXPECT_THROW(display_device::check_display_query_stop(), display_device::DisplayQueryStopped);
}

TEST_F_S_MOCKED(ApplySettings, StopAfterSavedModeStillCompletesApply) {
  bool stopped {false};
  const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
    display_device::DisplayRecoveryBehavior::Skip,
    {.stopped = [&stopped] { return stopped; }, .wait_for_stop = {}}
  };
  auto display_data {ut_consts::PAM_3_ACTIVE};
  display_data->m_paths.resize(1);
  display_data->m_modes.resize(1);

  const display_device::DisplayMode requested {{1280, 720}, {120, 1}};
  const display_device::SingleDisplayConfigState expected_state {
    .m_initial = {{{"DeviceId1"}}, {"DeviceId1"}},
    .m_modified = {
      .m_topology = {{"DeviceId1"}},
      .m_original_modes = {{"DeviceId1", {{1920, 1080}, {120, 1}}}},
      .m_original_hdr_states = {{"DeviceId1", display_device::HdrState::Disabled}}
    }
  };
  const auto persistence {std::make_shared<StrictMock<display_device::MockSettingsPersistence>>()};
  EXPECT_CALL(*persistence, load()).WillOnce(Return(std::vector<std::uint8_t> {}));
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, SDC_VALIDATE | SDC_USE_DATABASE_CURRENT))
    .WillOnce(Return(ERROR_SUCCESS));
  EXPECT_CALL(*m_layer, getErrorString(ERROR_SUCCESS))
    .Times(::testing::AtMost(1))
    .WillRepeatedly(Return("Success"));
  expectDisplayPaths();
  EXPECT_CALL(*m_layer, queryDisplayConfig(_)).WillRepeatedly([&](auto) {
    display_device::check_display_query_stop();
    return display_data;
  });
  EXPECT_CALL(*m_layer, getFriendlyName(_)).WillOnce(Return("FriendlyName1"));
  EXPECT_CALL(*m_layer, getEdid(_)).WillOnce(Return(std::vector<std::byte> {}));
  EXPECT_CALL(*m_layer, getSupportedDisplayModes(_))
    .WillOnce(Return(std::vector<display_device::DisplayMode> {requested}));
  EXPECT_CALL(*m_layer, getPreferredResolution(_)).WillOnce(Return(std::nullopt));

  InSequence sequence;
  constexpr UINT32 saved_mode_flags {
    SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VIRTUAL_MODE_AWARE | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES
  };
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, saved_mode_flags))
    .WillOnce([&](const auto &, const auto &modes, auto) {
      display_data->m_modes = modes;
      stopped = true;
      return ERROR_SUCCESS;
    });
  EXPECT_CALL(*m_layer, getHdrState(_))
    .Times(2)
    .WillRepeatedly(Return(display_device::HdrState::Disabled));
  EXPECT_CALL(*m_layer, setHdrState(_, display_device::HdrState::Enabled)).WillOnce(Return(true));
  const auto serialized_state {serializeState(expected_state)};
  ASSERT_TRUE(serialized_state);
  EXPECT_CALL(*persistence, store(*serialized_state)).WillOnce(Return(true));

  display_device::SettingsManager manager {
    std::make_shared<display_device::WinDisplayDevice>(m_layer), nullptr,
    std::make_unique<display_device::PersistentState>(persistence), {}
  };
  const display_device::SingleDisplayConfiguration config {
    .m_device_id = "DeviceId1",
    .m_resolution = requested.m_resolution,
    .m_hdr_state = display_device::HdrState::Enabled
  };
  EXPECT_EQ(manager.applySettings(config), display_device::SettingsManager::ApplyResult::Ok);
  EXPECT_THROW(display_device::check_display_query_stop(), display_device::DisplayQueryStopped);
}

TEST_F_S_MOCKED(RevertSettings, StopAfterTopologyStillRestoresModesAndClearsState) {
  bool stopped {false};
  const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
    display_device::DisplayRecoveryBehavior::Skip,
    {.stopped = [&stopped] { return stopped; }, .wait_for_stop = {}}
  };
  auto display_data {ut_consts::PAM_3_ACTIVE};
  const display_device::DisplayMode original_mode {{1280, 720}, {120, 1}};
  const display_device::SingleDisplayConfigState saved_state {
    .m_initial = {{{"DeviceId1"}}, {"DeviceId1"}},
    .m_modified = {
      .m_topology = {{"DeviceId1"}, {"DeviceId2"}, {"DeviceId4"}},
      .m_original_modes = {{"DeviceId1", original_mode}}
    }
  };
  const auto persistence {std::make_shared<StrictMock<display_device::MockSettingsPersistence>>()};
  const auto audio {std::make_shared<StrictMock<display_device::MockAudioContext>>()};
  EXPECT_CALL(*persistence, load()).WillOnce(Return(serializeState(saved_state)));
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, SDC_VALIDATE | SDC_USE_DATABASE_CURRENT))
    .WillOnce(Return(ERROR_SUCCESS));
  EXPECT_CALL(*m_layer, getErrorString(ERROR_SUCCESS))
    .Times(::testing::AtMost(1))
    .WillRepeatedly(Return("Success"));
  expectDisplayPaths();
  EXPECT_CALL(*m_layer, queryDisplayConfig(_)).WillRepeatedly([&](auto) {
    display_device::check_display_query_stop();
    return display_data;
  });
  EXPECT_CALL(*m_layer, getSupportedDisplayModes(_))
    .WillOnce(Return(std::vector<display_device::DisplayMode> {original_mode}));
  EXPECT_CALL(*m_layer, getPreferredResolution(_)).WillOnce(Return(std::nullopt));

  InSequence sequence;
  constexpr UINT32 topology_flags {
    SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE
  };
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, topology_flags))
    .WillOnce([&](const auto &, const auto &, auto) {
      display_data->m_paths.resize(1);
      display_data->m_modes.resize(1);
      stopped = true;
      return ERROR_SUCCESS;
    });
  constexpr UINT32 saved_mode_flags {
    SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VIRTUAL_MODE_AWARE | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES
  };
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, saved_mode_flags))
    .WillOnce([&](const auto &, const auto &modes, auto) {
      display_data->m_modes = modes;
      return ERROR_SUCCESS;
    });
  EXPECT_CALL(*persistence, clear()).WillOnce(Return(true));
  EXPECT_CALL(*audio, isCaptured()).WillOnce(Return(true));
  EXPECT_CALL(*audio, release());

  display_device::SettingsManager manager {
    std::make_shared<display_device::WinDisplayDevice>(m_layer), audio,
    std::make_unique<display_device::PersistentState>(persistence), {}
  };
  EXPECT_EQ(manager.revertSettings(), display_device::SettingsManager::RevertResult::Ok);
  EXPECT_THROW(display_device::check_display_query_stop(), display_device::DisplayQueryStopped);
}

TEST_F_S_MOCKED(RevertSettings, StopDuringScheduledTopologyQueryStopsRetry) {
  std::promise<void> topology_query;
  auto query_started {topology_query.get_future()};
  const auto device {std::make_shared<display_device::WinDisplayDevice>(m_layer)};

  InSequence sequence;
  EXPECT_CALL(*m_layer, setDisplayConfig(_, _, SDC_VALIDATE | SDC_USE_DATABASE_CURRENT))
    .WillOnce(Return(ERROR_SUCCESS));
  EXPECT_CALL(*m_layer, getErrorString(ERROR_SUCCESS))
    .Times(::testing::AtMost(1))
    .WillRepeatedly(Return("Success"));
  EXPECT_CALL(*m_layer, queryDisplayConfig(display_device::QueryType::Active))
    .WillOnce([&topology_query] {
      topology_query.set_value();
      display_device::check_display_query_stop();
      return ut_consts::PAM_NULL;
    });

  display_device::RetryScheduler<display_device::SettingsManager> scheduler {
    std::make_unique<display_device::SettingsManager>(
      device, nullptr, std::make_unique<display_device::PersistentState>(nullptr), display_device::WinWorkarounds {}
    )
  };
  scheduler.schedule([](auto &manager, auto &) {
    const display_device::DisplayRecoveryBehaviorGuard recovery_guard {
      display_device::DisplayRecoveryBehavior::Skip,
      {.stopped = [] { return true; }, .wait_for_stop = {}}
    };
    static_cast<void>(manager.revertSettings());
  }, {
    .m_sleep_durations = {std::chrono::milliseconds {1}},
    .m_execution = display_device::SchedulerOptions::Execution::ScheduledOnly
  });

  ASSERT_EQ(query_started.wait_for(std::chrono::seconds {5}), std::future_status::ready);
  // Take the scheduler lock so the worker has handled the stop before checking its state.
  EXPECT_FALSE(scheduler.execute([&scheduler](auto &) { return scheduler.isScheduled(); }));
}

TEST_F_S_MOCKED(SetCurrentTopology, TopologyWasSetAccordingToWinApi, OsAdjustedTopologyIsAccepted) {
  InSequence sequence;
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::All, sequence);

  UINT32 expected_flags {SDC_APPLY | SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES | SDC_VIRTUAL_MODE_AWARE};
  EXPECT_CALL(*m_layer, setDisplayConfig(getExpectedPathToBeSet(), std::vector<DISPLAYCONFIG_MODE_INFO> {}, expected_flags))
    .Times(1)
    .WillOnce(Return(ERROR_SUCCESS));

  // Called when getting the topology
  setupExpectCallFor3ActivePathsAndModes(display_device::QueryType::Active, sequence);

  // The API reports a different valid topology; production accepts OS-adjusted topologies.
  EXPECT_TRUE(m_win_dd.setTopology({{"DeviceId1"}}));
}
