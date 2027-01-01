Feature: Simulated time

  @nffwsim-time-1:1
  Scenario Outline: A schedule of <rate> Hz has <rate> runs in each second, without drift
    Given the test case
      """
      begin rate_case 0.1
      var one float 1
      sch simulated 3
      mod - sch_sim simulated <rate>
      # Counts the runs
      mod runs add_f simulated runs.out @one
      end rate_case
      """
    And the device runs the test case
    And "runs.out" is recorded in each run of "simulated"
    And 1000 ms pass
    Then "runs.out" is <rate>
    When 9000 ms pass
    Then "runs.out" is <after>

    Examples:
      | rate | after |
      | 1000 | 10000 |
      | 3000 | 30000 |
      | 7    | 70    |

  @nffwsim-time-2:1
  Scenario Outline: Of two runs at the same time, the one of higher priority is first, with <first> first in the file
    Given the test case
      """
      begin order_case 0.1
      var value float 1
      sch high 3
      sch low 2
      mod - sch_sim <first> 1000
      mod - sch_sim <second> 1000
      mod from_high add_f high @value
      # Has the value of the same time only if high runs before low
      mod in_low add_f low from_high.out
      end order_case
      """
    And the device runs the test case
    And "in_low.out" is recorded in each run of "low"
    And 100 ms pass
    Then "in_low.out" is 1.0
    When the variable "value" is set to 2
    And 1 ms pass
    Then "in_low.out" is 2.0

    Examples:
      | first | second |
      | high  | low    |
      | low   | high   |

  @nffwsim-time-4:1
  Scenario: A schedule stops for a configured time, while the time and another schedule go on
    Given the test case
      """
      begin pause_case 0.1
      sch control 3
      mod - sch_sim control 1000
      # No run of control from 0.5 s to 1 s
      mod - sch_sim_pause control 500000 1000000
      mod beat heartbeat_source control
      mod permit arming_always control
      sch watch 2
      mod - sch_decim slow watch 1
      mod control_ok heartbeat_monitor watch beat.out 0.05
      mod armed arming_to_bool watch permit.out
      end pause_case
      """
    And the device runs the test case
    And "control_ok.healthy" and "armed.out" are recorded in each run of "watch"
    And 500 ms pass
    Then "control_ok.healthy" is true
    And "armed.out" is true
    When 400 ms pass
    Then "control_ok.healthy" is false
    And "armed.out" is false
    When 200 ms pass
    Then "control_ok.healthy" is true
    And "armed.out" is true
