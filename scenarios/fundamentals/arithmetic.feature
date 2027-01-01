Feature: Arithmetic and choice

  @nffwfun-calc-5:1
  Scenario Outline: <node> gives no number while an input is not a number
    Given the test case
      """
      begin arithmetic_case 0.1
      var divisor float 1
      var two float 2
      var four float 4
      sch calculating 3
      mod - sch_decim fast calculating 1
      # 1, or NaN while the divisor is 0
      mod input div_f calculating @divisor @divisor
      mod result <node> calculating <inputs>
      end arithmetic_case
      """
    And the device runs the test case
    And "input.out" and "result.out" are recorded in each run of "calculating"
    And 100 ms pass
    Then "input.out" is 1.0
    And "result.out" is <number>
    When the variable "divisor" is set to 0
    And 100 ms pass
    Then "input.out" is not a number
    And "result.out" is not a number
    When the variable "divisor" is set to 1
    And 100 ms pass
    Then "result.out" is <number>

    Examples:
      | node    | inputs               | number |
      | add_f   | input.out @two       | 3.0    |
      | add_f   | @two input.out       | 3.0    |
      | sub_f   | input.out @two       | -1.0   |
      | sub_f   | @two input.out       | 1.0    |
      | mul_f   | input.out @two       | 2.0    |
      | mul_f   | @two input.out       | 2.0    |
      | div_f   | input.out @two       | 0.5    |
      | div_f   | @two input.out       | 2.0    |
      | neg_f   | input.out            | -1.0   |
      | sin_f   | input.out            | 0.8415 |
      | min_f   | input.out @two       | 1.0    |
      | min_f   | @two input.out       | 1.0    |
      | max_f   | input.out @two       | 2.0    |
      | max_f   | @two input.out       | 2.0    |
      | clamp_f | input.out @two @four | 2.0    |
      | clamp_f | @four input.out @two | 2.0    |
      | clamp_f | @four @two input.out | 1.0    |
      | clamp_f | input.out @four @two | 2.0    |
      | map_f   | input.out 0 4 0 8    | 2.0    |
      | map_f   | input.out 0 4 8 0    | 6.0    |

  @nffwfun-calc-5:1
  Scenario: A selection gives no number only while the chosen input is not a number
    Given the test case
      """
      begin select_case 0.1
      var divisor float 0
      var four float 4
      var choose bool false
      sch selecting 3
      mod - sch_decim fast selecting 1
      # NaN, as the divisor is 0
      mod input div_f selecting @divisor @divisor
      mod selected select_f selecting @choose input.out @four
      end select_case
      """
    And the device runs the test case
    And "input.out" and "selected.out" are recorded in each run of "selecting"
    And 100 ms pass
    Then "input.out" is not a number
    And "selected.out" is 4.0
    When the variable "choose" is set to true
    And 100 ms pass
    Then "selected.out" is not a number
