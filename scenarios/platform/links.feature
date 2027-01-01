Feature: Links

  @nffwplt-link-1:1
  Scenario Outline: An input reads the output that its line names, in <place>
    Given the test case
      """
      begin earlier 0.1
      var ten float 10
      sch background 2
      mod - sch_decim slow background 1
      mod stage_before add_f background @ten
      end earlier
      begin reading 0.1
      var one float 1
      var two float 2
      sch control 3
      mod - sch_decim fast control 1
      mod line_before add_f control @one
      mod reader add_f control <output>
      mod line_after add_f control @two
      end reading
      """
    And the device runs the test case
    And "reader.out" is recorded in each run of "control"
    When 100 ms pass
    Then "reader.out" is <value>

    Examples:
      | place             | output           | value |
      | an earlier line   | line_before.out  | 1     |
      | a later line      | line_after.out   | 2     |
      | an earlier stage  | stage_before.out | 10    |

  @nffwplt-link-2:1
  Scenario Outline: An input takes only an output of its own type: <output> at the input of <input>
    Given the test case
      """
      begin types 0.1
      var level float 1
      var on bool true
      sch control 3
      mod - sch_decim fast control 1
      mod number add_f control @level
      mod truth not_b control @on
      mod permit arming_from_bool control @on
      mod beat heartbeat_source control
      <reader>
      end types
      """
    When the device loads the test case
    Then the load stops in line 10 of the test case with "<reason>"

    Examples:
      | output        | input         | reader                                      | reason              |
      | A number      | a permit      | mod - arming_to_bool control number.out     | Bad type number.out |
      | A truth value | a permit      | mod - arming_to_bool control truth.out      | Bad type truth.out  |
      | A permit      | a truth value | mod - not_b control permit.out              | Bad type permit.out |
      | A truth value | a number      | mod - add_f control truth.out               | Bad type truth.out  |
      | A heartbeat   | a permit      | mod - arming_to_bool control beat.out       | Bad type beat.out   |
      | A permit      | a heartbeat   | mod - heartbeat_monitor control permit.out 1 | Bad type permit.out |

  @nffwplt-link-3:1
  Scenario Outline: A link to <source> is an error in its line
    Given the test case
      """
      begin first 0.1
      var one float 1
      sch control 3
      mod - sch_decim fast control 1
      mod present add_f control @one
      mod reader add_f control <output>
      end first
      begin second 0.1
      var two float 2
      sch late 2
      mod - sch_decim fast late 1
      mod later add_f late @two
      end second
      """
    When the device loads the test case
    Then the load stops in line 6 of the test case with "Unknown <output>"

    Examples:
      | source                 | output      |
      | an unknown node        | absent.out  |
      | an unknown output      | present.sum |
      | a node of a later stage | later.out  |
