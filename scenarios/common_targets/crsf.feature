Feature: CRSF receiver
  # These scenarios run in real time, as a receiver measures a loss of the signal in it

  @nffwcom-rcv-3:1 @nffwfun-arm-3:1 @real_time
  Scenario: The loss of the CRSF signal ends the permit
    Given the test case
      """
      begin signal_case 0.1
      per port host_tty_loop
      sch gating 3
      mod - sch_decim slow gating 1
      mod rx crsf port - 50
      mod pre_arm threshold_f gating rx.ch1 0 0.2
      mod arm threshold_f gating rx.ch2 0 0.2
      mod good not_b gating rx.signal_loss
      mod gate arming_gate gating pre_arm.out arm.out good.out good.out
      mod permit arming_to_bool gating gate.out
      end signal_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And the CRSF receiver sends channel 1 at -1 and channel 2 at -1 every 20 ms
    And 200 ms pass
    And the CRSF receiver sends channel 1 at 1 and channel 2 at -1 every 20 ms
    And 200 ms pass
    And the CRSF receiver sends channel 1 at 1 and channel 2 at 1 every 20 ms
    And 200 ms pass
    Then "permit.out" is true
    When no more bytes arrive at the serial port
    And 500 ms pass
    Then "permit.out" is false

  @nffwcom-rcv-3:1 @real_time
  Scenario: The CRSF node reports the loss of the signal while it still gets frames without channels
    Given the test case
      """
      begin statistics_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx crsf port - 50
      end statistics_case
      """
    And the device runs the test case
    And "rx.signal_loss" and "rx.link_quality" are recorded in each run of "watch"
    And the CRSF receiver sends channel 1 at 0.5 and channel 2 at -0.5 every 20 ms
    And 200 ms pass
    Then "rx.signal_loss" is false
    And "rx.link_quality" is 0
    # CRSF link statistics: link quality 99 %
    When these bytes arrive at the serial port every 20 ms
      """
      c8 0c 14 3c 46 63 fb 01 06 03 32 64 0a a1
      """
    And 500 ms pass
    Then "rx.signal_loss" is true
    And "rx.link_quality" is 99

  @nffwcom-rcv-4:1 @real_time
  Scenario: The CRSF node runs its schedule also without a signal
    Given the test case
      """
      begin runs_case 0.1
      per port host_tty_loop
      sch receiving 4
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx crsf port receiving 50
      mod beat heartbeat_source receiving
      mod running heartbeat_monitor watch beat.out 0.3
      end runs_case
      """
    And the device runs the test case
    And "running.healthy" and "rx.signal_loss" are recorded in each run of "watch"
    And 500 ms pass
    Then "running.healthy" is true
    And "rx.signal_loss" is true
    When the CRSF receiver sends channel 1 at 0.5 and channel 2 at -0.5 every 20 ms
    And 200 ms pass
    Then "rx.signal_loss" is false
    When no more bytes arrive at the serial port
    And 1000 ms pass
    Then "running.healthy" is true
    And "rx.signal_loss" is true

  @nffwcom-rcv-2:1 @real_time
  Scenario: The CRSF node gives full travel as -1 and 1, and the centre as 0
    Given the test case
      """
      begin range_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx crsf port - 50
      end range_case
      """
    And the device runs the test case
    And "rx.ch1" and "rx.ch2" are recorded in each run of "watch"
    And the CRSF receiver sends channel 1 at 1 and channel 2 at -1 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is 1
    And "rx.ch2" is -1
    When the CRSF receiver sends channel 1 at -1 and channel 2 at 0 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    And "rx.ch2" is 0

  @nffwcom-rcv-1:1 @real_time
  Scenario: A CRSF frame with a wrong bit does not change the channels
    Given the test case
      """
      begin damaged_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx crsf port - 50
      end damaged_case
      """
    And the device runs the test case
    And "rx.ch1" and "rx.link_quality" are recorded in each run of "watch"
    And the CRSF receiver sends channel 1 at -1 and channel 2 at 0 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    # CRSF channels with 1 at 1 and a wrong bit in byte 11, then link statistics: link quality 99 %
    When these bytes arrive at the serial port every 20 ms
      """
      c8 18 16 13 07 1f f8 c0 07 3e f1 81 0f 7c e0 03 1f f8 c0 07 3e f0 81 0f 7c 17
      c8 0c 14 3c 46 63 fb 01 06 03 32 64 0a a1
      """
    And 200 ms pass
    Then "rx.ch1" is -1
    And "rx.link_quality" is 99
    When the CRSF receiver sends channel 1 at 1 and channel 2 at 0 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is 1

  @nffwcom-rcv-1:1 @real_time
  Scenario: A CRSF frame that is too short for its channels does not change them
    Given the test case
      """
      begin short_case 0.1
      per port host_tty_loop
      sch watch 3
      mod - sch_decim slow watch 1
      mod rx crsf port - 50
      end short_case
      """
    And the device runs the test case
    And "rx.ch1" and "rx.link_quality" are recorded in each run of "watch"
    And the CRSF receiver sends channel 1 at -1 and channel 2 at 0 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is -1
    # CRSF channels with 1 at 1, without the last byte of them and with the right checksum, then link statistics
    When these bytes arrive at the serial port every 20 ms
      """
      c8 17 16 13 07 1f f8 c0 07 3e f0 81 0f 7c e0 03 1f f8 c0 07 3e f0 81 0f ef
      c8 0c 14 3c 46 63 fb 01 06 03 32 64 0a a1
      """
    And 200 ms pass
    Then "rx.ch1" is -1
    And "rx.link_quality" is 99
    When the CRSF receiver sends channel 1 at 1 and channel 2 at 0 every 20 ms
    And 200 ms pass
    Then "rx.ch1" is 1
