#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <errno.h>
#include <cstdint>

LOG_MODULE_REGISTER(adc_pwm_led, LOG_LEVEL_INF);

/* --------------------------------------------------------------------------
 * Configurable application parameters
 * -------------------------------------------------------------------------- */

namespace config {

/*
 * ADC resolution configured in app.overlay.
 */
constexpr std::uint32_t kAdcResolutionBits{12U};

constexpr std::uint32_t kAdcMaximumCode{
    (1U << kAdcResolutionBits) - 1U
};

/*
 * Average several samples to reduce normal ADC noise.
 */
constexpr std::uint32_t kAveragingSampleCount{8U};

/*
 * Delay between samples used for one averaged measurement.
 */
constexpr std::uint32_t kInterSampleDelayUs{200U};

/*
 * Delay between displayed measurements and PWM updates.
 */
constexpr std::uint32_t kMeasurementPeriodMs{100U};

/*
 * PWM period:
 *
 * 1,000,000 ns = 1 ms
 * PWM frequency = 1 / 0.001 s = 1000 Hz
 */
constexpr std::uint32_t kPwmPeriodNanoseconds{
    1'000'000U
};

/*
 * Per-mille representation:
 *
 * 0    = 0.0%
 * 500  = 50.0%
 * 1000 = 100.0%
 */
constexpr std::uint32_t kMaximumDutyPermille{1000U};

static_assert(
    kAveragingSampleCount > 0U,
    "Averaging sample count must be greater than zero");

static_assert(
    kAdcResolutionBits > 0U &&
    kAdcResolutionBits < 32U,
    "ADC resolution must be between 1 and 31 bits");

}  // namespace config

/* --------------------------------------------------------------------------
 * Devicetree definitions
 * -------------------------------------------------------------------------- */

#define ADC_NODE DT_PATH(zephyr_user)
#define PWM_LED_NODE DT_ALIAS(pwm_led0)

#if !DT_NODE_EXISTS(ADC_NODE)
#error "/zephyr,user node is missing from Devicetree"
#endif

#if !DT_NODE_HAS_PROP(ADC_NODE, io_channels)
#error "/zephyr,user must contain io-channels"
#endif

#if !DT_NODE_EXISTS(PWM_LED_NODE)
#error "pwm-led0 alias is missing from the board Devicetree"
#endif

/*
 * First io-channels entry:
 *
 * io-channels = <&adc1 1>;
 */
static const adc_dt_spec adc_channel =
    ADC_DT_SPEC_GET_BY_IDX(ADC_NODE, 0);

/*
 * The NUCLEO-G474RE board defines:
 *
 * pwm-led0 → PWM2 → channel 1 → PA5
 */
static const pwm_dt_spec pwm_led =
    PWM_DT_SPEC_GET(PWM_LED_NODE);

/* --------------------------------------------------------------------------
 * ADC runtime storage
 * -------------------------------------------------------------------------- */

static std::uint32_t sample_buffer{0U};

static adc_sequence adc_sequence_config{
    .buffer = &sample_buffer,
    .buffer_size = sizeof(sample_buffer),
};

/* --------------------------------------------------------------------------
 * Application measurement type
 * -------------------------------------------------------------------------- */

struct Measurement {
    std::uint32_t raw{0U};
    std::int32_t millivolts{0};
    bool millivolts_valid{false};

    std::uint32_t duty_permille{0U};
    std::uint32_t pulse_nanoseconds{0U};
};

/* --------------------------------------------------------------------------
 * ADC initialization
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int initializeAdc()
{
    if (!adc_is_ready_dt(&adc_channel)) {
        LOG_ERR("ADC controller is not ready");
        return -ENODEV;
    }

    int ret =
        adc_channel_setup_dt(&adc_channel);

    if (ret < 0) {
        LOG_ERR("ADC channel setup failed: %d", ret);
        return ret;
    }

    ret = adc_sequence_init_dt(
        &adc_channel,
        &adc_sequence_config);

    if (ret < 0) {
        LOG_ERR("ADC sequence initialization failed: %d",
                ret);
        return ret;
    }

    LOG_INF("ADC initialized: resolution=%u bits",
            static_cast<unsigned int>(
                config::kAdcResolutionBits));

    return 0;
}

/* --------------------------------------------------------------------------
 * PWM initialization
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int initializePwm()
{
    if (!pwm_is_ready_dt(&pwm_led)) {
        LOG_ERR("PWM controller is not ready");
        return -ENODEV;
    }

    /*
     * Start with zero pulse width so the LED is initially off.
     *
     * pwm_set_dt() allows the application to provide a runtime period
     * instead of using the period stored in the board Devicetree.
     */
    const int ret = pwm_set_dt(
        &pwm_led,
        config::kPwmPeriodNanoseconds,
        0U);

    if (ret < 0) {
        LOG_ERR("Initial PWM configuration failed: %d",
                ret);
        return ret;
    }

    LOG_INF("PWM initialized: frequency=1000 Hz, pin=PA5");

    return 0;
}

/* --------------------------------------------------------------------------
 * Single ADC conversion
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int readSingleAdcSample(
    std::uint32_t& raw_value)
{
    /*
     * Clear all 32 bits because the STM32 ADC driver may write
     * only part of this storage.
     */
    sample_buffer = 0U;

    const int ret = adc_read_dt(
        &adc_channel,
        &adc_sequence_config);

    if (ret < 0) {
        return ret;
    }

    raw_value = sample_buffer;
    return 0;
}

/* --------------------------------------------------------------------------
 * Averaged ADC conversion
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int readAveragedAdcSample(
    std::uint32_t& averaged_raw)
{
    std::uint64_t sample_sum{0U};

    for (std::uint32_t index{0U};
         index < config::kAveragingSampleCount;
         ++index) {

        std::uint32_t raw_sample{0U};

        const int ret =
            readSingleAdcSample(raw_sample);

        if (ret < 0) {
            return ret;
        }

        sample_sum += raw_sample;

        if ((index + 1U) <
            config::kAveragingSampleCount) {

            k_busy_wait(
                config::kInterSampleDelayUs);
        }
    }

    /*
     * Addition of divisor / 2 performs integer rounding.
     */
    averaged_raw =
        static_cast<std::uint32_t>(
            (sample_sum +
             (config::kAveragingSampleCount / 2U)) /
            config::kAveragingSampleCount);

    return 0;
}

/* --------------------------------------------------------------------------
 * Conversion calculations
 * -------------------------------------------------------------------------- */

[[nodiscard]] static std::uint32_t rawToDutyPermille(
    std::uint32_t raw_value)
{
    /*
     * Protect the PWM calculation if an unexpected ADC result is
     * larger than the configured 12-bit maximum.
     */
    const std::uint32_t clamped_raw =
        (raw_value > config::kAdcMaximumCode)
            ? config::kAdcMaximumCode
            : raw_value;

    const std::uint64_t numerator =
        static_cast<std::uint64_t>(clamped_raw) *
        config::kMaximumDutyPermille +
        (config::kAdcMaximumCode / 2U);

    return static_cast<std::uint32_t>(
        numerator / config::kAdcMaximumCode);
}

[[nodiscard]] static std::uint32_t rawToPulseNanoseconds(
    std::uint32_t raw_value)
{
    const std::uint32_t clamped_raw =
        (raw_value > config::kAdcMaximumCode)
            ? config::kAdcMaximumCode
            : raw_value;

    /*
     * 64-bit multiplication prevents overflow:
     *
     * pulse = raw × PWM period / ADC maximum
     */
    const std::uint64_t numerator =
        static_cast<std::uint64_t>(clamped_raw) *
        config::kPwmPeriodNanoseconds +
        (config::kAdcMaximumCode / 2U);

    return static_cast<std::uint32_t>(
        numerator / config::kAdcMaximumCode);
}

/* --------------------------------------------------------------------------
 * Complete measurement acquisition
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int acquireMeasurement(
    Measurement& measurement)
{
    int ret =
        readAveragedAdcSample(measurement.raw);

    if (ret < 0) {
        return ret;
    }

    measurement.millivolts =
        static_cast<std::int32_t>(
            measurement.raw);

    ret = adc_raw_to_millivolts_dt(
        &adc_channel,
        &measurement.millivolts);

    measurement.millivolts_valid =
        (ret >= 0);

    measurement.duty_permille =
        rawToDutyPermille(measurement.raw);

    measurement.pulse_nanoseconds =
        rawToPulseNanoseconds(measurement.raw);

    /*
     * Millivolt conversion failure does not invalidate the raw ADC
     * value or the PWM calculation.
     */
    return 0;
}

/* --------------------------------------------------------------------------
 * PWM output update
 * -------------------------------------------------------------------------- */

[[nodiscard]] static int updateLedBrightness(
    const Measurement& measurement)
{
    /*
     * PWM period remains fixed at 1 ms.
     * Only pulse width changes.
     */
    return pwm_set_dt(
        &pwm_led,
        config::kPwmPeriodNanoseconds,
        measurement.pulse_nanoseconds);
}

/* --------------------------------------------------------------------------
 * Measurement logging
 * -------------------------------------------------------------------------- */

static void logMeasurement(
    const Measurement& measurement)
{
    const unsigned int whole_percent =
        static_cast<unsigned int>(
            measurement.duty_permille / 10U);

    const unsigned int decimal_percent =
        static_cast<unsigned int>(
            measurement.duty_permille % 10U);

    if (measurement.millivolts_valid) {
        LOG_INF(
            "raw=%u voltage=%d mV duty=%u.%u%% pulse=%u ns",
            static_cast<unsigned int>(
                measurement.raw),
            static_cast<int>(
                measurement.millivolts),
            whole_percent,
            decimal_percent,
            static_cast<unsigned int>(
                measurement.pulse_nanoseconds));
    } else {
        LOG_INF(
            "raw=%u voltage=N/A duty=%u.%u%% pulse=%u ns",
            static_cast<unsigned int>(
                measurement.raw),
            whole_percent,
            decimal_percent,
            static_cast<unsigned int>(
                measurement.pulse_nanoseconds));
    }
}

/* --------------------------------------------------------------------------
 * Main application
 * -------------------------------------------------------------------------- */

int main()
{
    int ret = initializeAdc();

    if (ret < 0) {
        LOG_ERR("ADC initialization failed: %d", ret);
        return ret;
    }

    ret = initializePwm();

    if (ret < 0) {
        LOG_ERR("PWM initialization failed: %d", ret);
        return ret;
    }

    LOG_INF("Potentiometer-controlled LED started");

    std::uint32_t consecutive_failures{0U};

    while (true) {
        Measurement measurement{};

        ret = acquireMeasurement(measurement);

        if (ret < 0) {
            ++consecutive_failures;

            LOG_ERR(
                "ADC acquisition failed: %d, failures=%u",
                ret,
                static_cast<unsigned int>(
                    consecutive_failures));

            k_sleep(
                K_MSEC(config::kMeasurementPeriodMs));

            continue;
        }

        ret = updateLedBrightness(measurement);

        if (ret < 0) {
            ++consecutive_failures;

            LOG_ERR(
                "PWM update failed: %d, failures=%u",
                ret,
                static_cast<unsigned int>(
                    consecutive_failures));

            k_sleep(
                K_MSEC(config::kMeasurementPeriodMs));

            continue;
        }

        consecutive_failures = 0U;

        logMeasurement(measurement);

        k_sleep(
            K_MSEC(config::kMeasurementPeriodMs));
    }
}