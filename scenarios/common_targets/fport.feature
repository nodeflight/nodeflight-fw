Feature: FPort receiver
  # These scenarios run in real time, as a receiver measures a loss of the signal in it

  @nffwcom-rcv-3:1 @nffwfun-arm-3:1 @real_time
  Scenario: The loss of the FPort signal ends the permit
    Given the test case
      """
      begin signal_case 0.1
      per port host_tty_loop
      sch gating 3
      mod - sch_decim slow gating 1
      mod rx fport port -
      mod pre_arm threshold_f gating rx.ch1 0 0.2
      mod arm threshold_f gating rx.ch2 0 0.2
      mod good not_b gating rx.signal_loss
      mod gate arming_gate gating pre_arm.out arm.out good.out good.out
      mod permit arming_to_bool gating gate.out
      end signal_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And the FPort receiver sends channel 1 at -1 and channel 2 at -1 every 10 ms
    And 200 ms pass
    And the FPort receiver sends channel 1 at 1 and channel 2 at -1 every 10 ms
    And 200 ms pass
    And the FPort receiver sends channel 1 at 1 and channel 2 at 1 every 10 ms
    And 200 ms pass
    Then "permit.out" is true
    When no more bytes arrive at the serial port
    And 500 ms pass
    Then "permit.out" is false

  @nffwcom-rcv-5:1 @nffwfun-arm-3:1 @real_time
  Scenario: A failsafe that the FPort receiver reports ends the permit
    Given the test case
      """
      begin failsafe_case 0.1
      per port host_tty_loop
      sch gating 3
      mod - sch_decim slow gating 1
      mod rx fport port -
      mod pre_arm threshold_f gating rx.ch1 0 0.2
      mod arm threshold_f gating rx.ch2 0 0.2
      mod good not_b gating rx.failsafe
      mod gate arming_gate gating pre_arm.out arm.out good.out good.out
      mod permit arming_to_bool gating gate.out
      end failsafe_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And the FPort receiver sends channel 1 at -1 and channel 2 at -1 every 10 ms
    And 200 ms pass
    And the FPort receiver sends channel 1 at 1 and channel 2 at -1 every 10 ms
    And 200 ms pass
    And the FPort receiver sends channel 1 at 1 and channel 2 at 1 every 10 ms
    And 200 ms pass
    Then "permit.out" is true
    When the FPort receiver reports a failsafe and sends channel 1 at 1 and channel 2 at 1 every 10 ms
    And 500 ms pass
    Then "permit.out" is false

  @nffwcom-rcv-3:1 @real_time
  Scenario: The FPort node reports the loss of the signal while it still gets frames without channels
    Given the test case
      """
      begin downlink_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx fport port -
      end downlink_case
      """
    And the device runs the test case
    And "rx.signal_loss" is recorded in each run of "watch"
    And the FPort receiver sends channel 1 at 0.5 and channel 2 at -0.5 every 10 ms
    And 200 ms pass
    Then "rx.signal_loss" is false
    # FPort downlink frame, from the description of the protocol
    When these bytes arrive at the serial port every 10 ms
      """
      7e 08 01 00 00 00 00 00 00 00 f6 7e
      """
    And 500 ms pass
    Then "rx.signal_loss" is true

  @nffwcom-rcv-4:1 @real_time
  Scenario: The FPort node runs its schedule also without a signal
    Given the test case
      """
      begin runs_case 0.1
      per port host_tty_loop
      sch receiving 4
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx fport port receiving
      mod beat heartbeat_source receiving
      mod running heartbeat_monitor watch beat.out 0.3
      end runs_case
      """
    And the device runs the test case
    And "running.healthy" and "rx.signal_loss" are recorded in each run of "watch"
    And 500 ms pass
    Then "running.healthy" is true
    And "rx.signal_loss" is true
    When the FPort receiver sends channel 1 at 0.5 and channel 2 at -0.5 every 10 ms
    And 200 ms pass
    Then "rx.signal_loss" is false
    When no more bytes arrive at the serial port
    And 1000 ms pass
    Then "running.healthy" is true
    And "rx.signal_loss" is true

  @nffwcom-rcv-2:1 @real_time
  Scenario: The FPort node gives full travel as -1 and 1, and the centre as 0
    Given the test case
      """
      begin range_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx fport port -
      end range_case
      """
    And the device runs the test case
    And "rx.ch1" and "rx.ch2" are recorded in each run of "watch"
    And the FPort receiver sends channel 1 at 1 and channel 2 at -1 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is 1
    And "rx.ch2" is -1
    When the FPort receiver sends channel 1 at -1 and channel 2 at 0 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    And "rx.ch2" is 0

  @nffwcom-rcv-1:1 @real_time
  Scenario: An FPort frame with a wrong bit does not change the channels
    Given the test case
      """
      begin damaged_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx fport port -
      end damaged_case
      """
    And the device runs the test case
    And "rx.ch1" is recorded in each run of "watch"
    And the FPort receiver sends channel 1 at -1 and channel 2 at 0 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    # FPort channels with 1 at 1 and a wrong bit in byte 11
    When these bytes arrive at the serial port every 10 ms
      """
      7e 19 00 13 07 1f f8 c0 07 3e f1 81 0f 7c e0 03 1f f8 c0 07 3e f0 81 0f 7c 00 64 4c 7e
      """
    And 200 ms pass
    Then "rx.ch1" is -1
    When the FPort receiver sends channel 1 at 1 and channel 2 at 0 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is 1

  @nffwcom-rcv-1:1 @real_time
  Scenario: An FPort frame whose length is wrong does not change the channels
    Given the test case
      """
      begin short_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx fport port -
      end short_case
      """
    And the device runs the test case
    And "rx.ch1" is recorded in each run of "watch"
    And the FPort receiver sends channel 1 at -1 and channel 2 at 0 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    # FPort channels with 1 at 1, without the last byte of them and with the right checksum. The length still counts it
    When these bytes arrive at the serial port every 10 ms
      """
      7e 19 00 13 07 1f f8 c0 07 3e f0 81 0f 7c e0 03 1f f8 c0 07 3e f0 81 0f 00 64 c8 7e
      """
    And 200 ms pass
    Then "rx.ch1" is -1
    When the FPort receiver sends channel 1 at 1 and channel 2 at 0 every 10 ms
    And 200 ms pass
    Then "rx.ch1" is 1
