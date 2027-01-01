Feature: Requests of a host

  @nffwmgt-ctl-3:2
  Scenario: A host cannot change a parameter in operation
    Given the test case
      """
      begin operation_case 0.1
      var gain float 2
      sch control 3
      mod - sch_decim fast control 1
      mod operate sim_in_b control operate
      mod permit arming_from_bool control operate.out
      mod - nfcp_armed permit.out
      mod square mul_f control @gain @gain
      end operation_case
      """
    And the device runs the test case
    And "square.out" is recorded in each run of "control"
    And the variable "gain" is set to 3
    And 10 ms pass
    Then "square.out" is 9
    When the input "operate" is set to true
    And 10 ms pass
    Then the device refuses to set the variable "gain" to 4
    And 10 ms pass
    And "square.out" is 9
    When the input "operate" is set to false
    And 10 ms pass
    And the variable "gain" is set to 5
    And 10 ms pass
    Then "square.out" is 25

  @nffwmgt-ctl-3:2
  Scenario: A host cannot restart the device in operation
    Given the test case
      """
      begin restart_case 0.1
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod operate sim_in_b control operate
      mod permit arming_from_bool control operate.out
      mod - nfcp_armed permit.out
      end restart_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    And the input "operate" is set to true
    And 10 ms pass
    Then the device refuses a restart
    And 10 ms pass
    And "uptime.out" is 20
    When the input "operate" is set to false
    And 10 ms pass
    And the device restarts
    And "uptime.out" is recorded in each run of "control"
    And 10 ms pass
    Then "uptime.out" is 10

  @nffwmgt-val-1:1
  Scenario: All values that a host gets together are from the same run
    Given the test case
      """
      begin sample_case 0.1
      var speed float 1000
      var one float 1
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start, by the first and the last node of a run
      mod first int_f control @speed
      mod middle mul_f control first.out @one
      mod last mul_f control middle.out @one
      end sample_case
      """
    And the device runs the test case
    And "first.out" and "last.out" are recorded in each run of "control"
    When 100 ms pass
    Then "first.out" is 100
    And "last.out" is 100

  @nffwmgt-val-3:1
  Scenario: A host selects other values and another schedule while the application runs
    Given the test case
      """
      begin selection_case 0.1
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      sch report 2
      mod - sch_decim slow report 1
      # Milliseconds since the start, in each schedule
      mod uptime int_f control @speed
      mod reported int_f report @speed
      end selection_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    And 100 ms pass
    Then "uptime.out" is 100
    When "reported.out" is recorded in each run of "report"
    And 50 ms pass
    Then "reported.out" is 150
    And "reported.out" changed in each run

  @nffwmgt-ctl-6:1
  Scenario: A host learns where the load has stopped
    Given the test case
      """
      begin stopped_case 0.1
      sch control 3
      mod - sch_decim fast control 1
      mod output mul_f control missing.out missing.out
      end stopped_case
      """
    When the device loads the test case
    Then the load stops in line 4 of the test case with "Unknown missing.out"
