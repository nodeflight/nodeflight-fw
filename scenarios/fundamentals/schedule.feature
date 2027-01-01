Feature: Division of a schedule

  @nffwfun-div-1:1
  Scenario Outline: The period of a divided schedule is the one of its source times the factor
    Given the test case
      """
      begin divide_case 0.1
      var one float 1
      sch divided 3
      mod - sch_decim fast divided <first>
      sch divided_again 3
      mod - sch_decim divided divided_again <second>
      # Adds the nominal period in each run
      mod seconds int_f divided_again @one
      end divide_case
      """
    And the device runs the test case
    And "seconds.out" is recorded in each run of "divided_again"
    And 10000 ms pass
    Then "seconds.out" is between 9.99 and 10.01
    When 10000 ms pass
    Then "seconds.out" is between 19.99 and 20.01

    Examples:
      | first | second |
      | 1     | 1      |
      | 4     | 1      |
      | 4     | 5      |
