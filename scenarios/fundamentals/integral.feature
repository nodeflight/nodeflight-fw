Feature: Integrals

  @nffwfun-calc-6:1
  Scenario Outline: The integral of <node> continues from its last value after an input that is not a number
    Given the test case
      """
      begin integral_case 0.1
      var divisor float 1
      var off bool false
      var low float -4
      var high float 4
      sch integrating 3
      mod - sch_decim fast integrating 1
      # 1, or NaN while the divisor is 0
      mod input div_f integrating @divisor @divisor
      mod integral <node> integrating input.out <arguments>
      end integral_case
      """
    And the device runs the test case
    And "input.out" and "integral.out" are recorded in each run of "integrating"
    And 500 ms pass
    And the variable "divisor" is set to 0
    And 500 ms pass
    Then "input.out" is not a number
    And "integral.out" is between 0.49 and 0.51
    When the variable "divisor" is set to 1
    And 1000 ms pass
    Then "input.out" is 1.0
    And "integral.out" is between 1.49 and 1.51

    Examples:
      | node        | arguments            |
      | int_f       |                      |
      | int_wrap_f  | -4 4                 |
      | int_limit_f | @off @low @low @high |
