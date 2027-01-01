Feature: Limits of the constants of a filter

  @nffwfun-calc-8:1
  Scenario Outline: <node> with a constant that suits the period of its schedule loads
    Given the test case
      """
      begin suits_case 0.1
      var value float 1
      sch filtering 3
      # fast: 0.1 to 2827 rad/s, slow: 0.01 to 282.7 rad/s
      mod - sch_decim <source> filtering 1
      mod filter <node> filtering @value <constants>
      end suits_case
      """
    When the device loads the test case
    Then the load is complete

    Examples:
      | source | node            | constants |
      | fast   | lowpass_f       | 0.101     |
      | fast   | lowpass_f       | 2820      |
      | slow   | lowpass_f       | 0.0101    |
      | slow   | lowpass_f       | 282       |
      | slow   | highpass_f      | 282       |
      | slow   | lowpass2_f      | 282       |
      | slow   | notch_f         | 282 30    |
      | slow   | notch_f         | 200 282   |
      | slow   | bandpass_f      | 282 30    |
      | slow   | bandpass_f      | 200 282   |
      | slow   | der_f           | 282       |
      | slow   | lowpass_coef_f  | 282       |
      | slow   | highpass_coef_f | 282       |
      | slow   | lowpass2_coef_f | 282       |
      | slow   | notch_coef_f    | 30 282    |
      | slow   | notch_coef_f    | 282 50    |
      | slow   | bandpass_coef_f | 30 282    |
      | slow   | bandpass_coef_f | 282 50    |

  @nffwfun-calc-8:1
  Scenario Outline: <node> with a constant that does not suit the period of its schedule stops the load
    Given the test case
      """
      begin stops_case 0.1
      var value float 1
      sch filtering 3
      # fast: 0.1 to 2827 rad/s, slow: 0.01 to 282.7 rad/s
      mod - sch_decim <source> filtering 1
      mod filter <node> filtering @value <constants>
      end stops_case
      """
    When the device loads the test case
    Then the load stops in line 6 of the test case with "<what> too <side>, sch filtering"

    Examples:
      | source | node            | constants | what      | side |
      | fast   | lowpass_f       | 0.099     | Cutoff    | low  |
      | fast   | lowpass_f       | 2830      | Cutoff    | high |
      | slow   | lowpass_f       | 0.0099    | Cutoff    | low  |
      | slow   | lowpass_f       | 283       | Cutoff    | high |
      | slow   | highpass_f      | 283       | Cutoff    | high |
      | slow   | lowpass2_f      | 283       | Cutoff    | high |
      | slow   | notch_f         | 283 30    | Frequency | high |
      | slow   | notch_f         | 200 283   | Width     | high |
      | slow   | bandpass_f      | 283 30    | Frequency | high |
      | slow   | bandpass_f      | 200 283   | Width     | high |
      | slow   | der_f           | 283       | Cutoff    | high |
      | slow   | lowpass_coef_f  | 283       | Min       | high |
      | slow   | highpass_coef_f | 283       | Min       | high |
      | slow   | lowpass2_coef_f | 283       | Min       | high |
      | slow   | notch_coef_f    | 30 283    | Min       | high |
      | slow   | notch_coef_f    | 283 50    | Width     | high |
      | slow   | bandpass_coef_f | 30 283    | Min       | high |
      | slow   | bandpass_coef_f | 283 50    | Width     | high |
