Feature: Runs of schedules

  @nffwplt-sch-4:1
  Scenario: A schedule that follows another one reads the values of one complete run, also with a higher priority
    Given the test case
      """
      begin follow_case 0.1
      var one float 1
      sch source 1
      sch follower 3
      mod - sch_decim fast source 1
      mod - sch_decim source follower 1
      mod first int_f source @one
      mod last int_f source @one
      # The same count in the follower. A value of another run differs by 0.001
      mod own int_f follower @one
      mod first_behind sub_f follower own.out first.out
      mod last_behind sub_f follower own.out last.out
      end follow_case
      """
    And the device runs the test case
    And "first_behind.out" and "last_behind.out" are recorded in each run of "follower"
    When 100 ms pass
    Then "first_behind.out" is 0
    And "last_behind.out" is 0

  @nffwplt-sch-8:1
  Scenario Outline: A stage cannot change a schedule of an earlier stage: <line>
    Given the test case
      """
      begin first 0.1
      var one float 1
      sch control 3
      mod - sch_decim fast control 1
      mod count int_f control @one
      end first
      begin second 0.1
      var two float 2
      sch own 2
      <text>
      end second
      """
    When the device loads the test case
    Then the load stops in line 10 of the test case with "Sch control of other stage"
    When "count.out" is recorded in each run of "control"
    And 100 ms pass
    Then "count.out" changed in each run
    And the schedule "own" has not run

    Examples:
      | line                    | text                        |
      | a node in this schedule | mod - sin_f control @two    |
      | a source for it         | mod - sch_decim own control 2 |

  @nffwplt-time-2:1
  Scenario: A node calculates with the nominal period of its schedule, also over a pause
    Given the test case
      """
      begin period_case 0.1
      var one float 1
      sch control 3
      mod - sch_sim control 100
      # No run of control from 0.5 s to 1.5 s
      mod - sch_sim_pause control 500000 1500000
      mod period time_diff_f control
      mod elapsed int_f control @one
      sch watch 2
      mod - sch_decim slow watch 1
      end period_case
      """
    And the device runs the test case
    And "period.out" and "elapsed.out" are recorded in each run of "watch"
    When 2000 ms pass
    Then "period.out" is 0.01
    And "elapsed.out" is between 0.98 and 1.02
