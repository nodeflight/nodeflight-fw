Feature: Heartbeat and monitor

  @nffwfun-beat-1:1 @nffwfun-beat-2:1
  Scenario: A monitor reports a schedule as running only after its first run
    Given the test case
      """
      begin first_beat_case 0.1
      sch control 3
      mod - sch_sim control 1000
      # The first run is after 1 s
      mod - sch_sim_pause control 0 1000000
      mod beat heartbeat_source control
      sch watch 2
      mod - sch_decim slow watch 1
      mod control_ok heartbeat_monitor watch beat.out 0.05
      end first_beat_case
      """
    And the device runs the test case
    And "control_ok.healthy" is recorded in each run of "watch"
    And 30 ms pass
    Then "control_ok.healthy" is false
    When 1100 ms pass
    Then "control_ok.healthy" is true

  @nffwfun-beat-1:1 @nffwfun-beat-2:1
  Scenario: A monitor reports a stopped schedule when its heartbeat is older than the limit
    Given the test case
      """
      begin old_beat_case 0.1
      sch control 3
      mod - sch_sim control 1000
      # The last run is at 0.999 s, so the heartbeat is 50 ms old at 1.049 s
      mod - sch_sim_pause control 1000000 2000000
      mod beat heartbeat_source control
      sch watch 2
      mod - sch_decim fast watch 1
      mod control_ok heartbeat_monitor watch beat.out 0.05
      end old_beat_case
      """
    And the device runs the test case
    And "control_ok.healthy" is recorded in each run of "watch"
    And 1048 ms pass
    Then "control_ok.healthy" is true
    When 2 ms pass
    Then "control_ok.healthy" is false
