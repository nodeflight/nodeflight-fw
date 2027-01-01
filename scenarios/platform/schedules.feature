Feature: Schedules

  @nffwplt-sch-2:1 @fixture
  Scenario: A timer on a schedule that has a source already is an error in the line of the timer
    Given the test case
      """
      begin two_sources_case 0.1
      sch control 3
      mod - sch_decim fast control 10
      per timer host_timer_1
      mod - sch_timer timer control 100
      end two_sources_case
      """
    When the device loads the test case
    Then the load stops in line 5 of the test case with "Sch control has source"
