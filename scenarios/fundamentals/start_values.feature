Feature: Outputs before the first run

  @nffwfun-calc-7:1
  Scenario Outline: The output of <node> is 0 before the first run
    Given the test case
      """
      begin start_case 0.1
      var two float 2
      var three float 3
      var yes bool true
      sch starting 3
      mod - sch_sim starting 1000
      # The first run is after 1 s
      mod - sch_sim_pause starting 0 1000000
      mod node <node> starting <inputs>
      sch reading 2
      mod - sch_decim fast reading 1
      end start_case
      """
    And the device runs the test case
    And "node.out" is recorded in each run of "reading"
    And 500 ms pass
    Then "node.out" is 0.0
    When 1000 ms pass
    Then "node.out" is <value>

    Examples:
      | node       | inputs             | value  |
      | add_f      | @three @two        | 5.0    |
      | sub_f      | @three @two        | 1.0    |
      | mul_f      | @three @two        | 6.0    |
      | div_f      | @three @two        | 1.5    |
      | neg_f      | @three             | -3.0   |
      | sin_f      | @three             | 0.1411 |
      | min_f      | @three @two        | 2.0    |
      | max_f      | @three @two        | 3.0    |
      | clamp_f    | @three @two @three | 3.0    |
      | map_f      | @three 0 10 20 30  | 23.0   |
      | select_f   | @yes @three @two   | 3.0    |
      | hold_f     | @three @yes        | 3.0    |
      | lowpass_f  | @three 200         | 3.0    |
      | lowpass2_f | @three 200         | 3.0    |
      | notch_f    | @three 200 30      | 3.0    |

  @nffwfun-calc-7:1
  Scenario Outline: The output of <node> is false before the first run
    Given the test case
      """
      begin start_bool_case 0.1
      var three float 3
      var yes bool true
      var no bool false
      sch starting 3
      mod - sch_sim starting 1000
      # The first run is after 1 s
      mod - sch_sim_pause starting 0 1000000
      mod node <node> starting <inputs>
      sch reading 2
      mod - sch_decim fast reading 1
      end start_bool_case
      """
    And the device runs the test case
    And "node.out" is recorded in each run of "reading"
    And 500 ms pass
    Then "node.out" is false
    When 1000 ms pass
    Then "node.out" is true

    Examples:
      | node        | inputs     |
      | and_b       | @yes @yes  |
      | or_b        | @yes @no   |
      | not_b       | @no        |
      | threshold_f | @three 1 0 |
      | hold_b      | @yes @yes  |

  @nffwfun-calc-7:1
  Scenario Outline: <node> starts at 0, or at the lower end of an interval without 0
    Given the test case
      """
      begin start_integral_case 0.1
      var three float 3
      sch starting 3
      mod - sch_sim starting 1000
      # The first run is after 1 s
      mod - sch_sim_pause starting 0 1000000
      mod node <node> starting <inputs>
      sch reading 2
      mod - sch_decim fast reading 1
      end start_integral_case
      """
    And the device runs the test case
    And "node.out" is recorded in each run of "reading"
    And 500 ms pass
    Then "node.out" is <start>
    When 1000 ms pass
    Then "node.out" is between <low> and <high>

    Examples:
      | node       | inputs       | start | low   | high  |
      | int_f      | @three       | 0.0   | 1.49  | 1.51  |
      | int_wrap_f | @three -1 2  | 0.0   | 1.49  | 1.51  |
      | int_wrap_f | @three 0 1   | 0.0   | 0.49  | 0.51  |
      | int_wrap_f | @three -1 0  | -1.0  | -0.51 | -0.49 |
      | int_wrap_f | @three 2 5   | 2.0   | 3.49  | 3.51  |
      | int_wrap_f | @three -5 -2 | -5.0  | -3.51 | -3.49 |
