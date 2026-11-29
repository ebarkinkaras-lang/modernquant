#pragma once

#include "theme_engine.hpp"
#include "live_market_data.hpp"
#include "news_sentiment.hpp"
#include "fundamentals.hpp"
#include "i18n.hpp"
#include <string>
#include <vector>
#include <cmath>
#include <format>
#include <iostream>
#include <algorithm>
#include <utility>

namespace quant {

enum class ForecastDirection {
    StrongBullish,  // 🚀 GÜÇLÜ YUKARI
    Bullish,        // 📈 YUKARI
    Neutral,        // ⚖️ NÖTR / KONSOLİDASYON
    Bearish,        // 📉 AŞAĞI
    StrongBearish   // 🔻 GÜÇLÜ AŞAĞI
};

struct ForecastResult {
    std::string symbol;
    std::string currency;
    int days{30};
    int trading_days{21};
    std::string horizon_name;
    double spot_price{0.0};
    double target_price{0.0};    // Medyan Log-Normal Hedef Fiyat
    double bull_target{0.0};     // +1 Sigma Kalibre Boğa Bandı
    double bear_support{0.0};    // -1 Sigma Kalibre Ayı Desteği
    double expected_return_pct{0.0};
    double bull_return_pct{0.0};
    double bear_return_pct{0.0};
    ForecastDirection direction{ForecastDirection::Neutral};
    std::string direction_label;
    double quant_score{0.0};     // -1.0 ile +1.0 arası tutarlı bilgi oranı skoru
    double tech_signal{0.0};
    double regime_confidence{1.0};   // Silahian Ch.4 nedensel rejim/sinyal-gürültü güven katsayısı
    double downside_tail_mult{1.0};  // Silahian Ch.7 Heston/Jump asimetrik kuyruk çarpanı (-1σ)
    double var_95_pct{0.0};          // Silahian Ch.4 vade içi %95 VaR düşüş riski (%)
    double cvar_95_pct{0.0};         // Silahian Ch.4 Expected Shortfall (CVaR %95) (%)
    std::string rationale;
};

struct MultiHorizonForecast {
    std::string symbol;
    std::string company_name;
    std::string currency;
    double spot_price{0.0};
    double vwap{0.0};
    double annualized_volatility{0.0};
    double atr_14{0.0};
    double sentiment_score{0.0};
    double sticky_sentiment_score{0.0};
    double sent_strength{0.0};
    double sent_dispersion{0.0};
    bool is_event_shock{false};
    std::string sentiment_label;
    bool is_live{true};
    bool has_live_news{false};

    // Optional Fundamental / Commodity Macro Additional Card
    bool has_fundamentals_card{false};
    FundamentalProfile fundamentals;
    bool has_yield_curve{false};
    TreasuryYieldCurveData yield_curve;
    RealTimeAssetData asset_snapshot;

    std::vector<ForecastResult> horizons; // 5, 21, 63 İş Günü (1H, 1A, 3A)
};

struct CausalFeatureSnapshot {
    double rev5{0.0};
    double rev10{0.0};
    double mom20{0.0};
    double mom60{0.0};
    double rsi_rev{0.0};
    double er20{0.0};
    double flow10{0.0};
    double clv3{0.0};
    double vsp{0.0};
    double sig_d{0.0};
    double composite{0.0};
    bool valid{false};
};

class QuantForecastEngine {
public:
    static int calendar_to_trading_days(int calendar_days) {
        if (calendar_days <= 1) return 1;
        if (calendar_days == 5) return 5; // Already 5 trading days (1 trading week)
        if (calendar_days == 7) return 5;
        if (calendar_days == 21) return 21;
        if (calendar_days == 30) return 21;
        if (calendar_days == 63) return 63;
        if (calendar_days == 90) return 63;
        return std::max(1, static_cast<int>(std::llround(static_cast<double>(calendar_days) * 252.0 / 365.25)));
    }

    // Core unified mathematical forecast engine on 252-trading-day convention (shared 1:1 with Backtest)
    static ForecastResult forecast_for_trading_days(const RealTimeAssetData& data,
                                                    int trading_days,
                                                    double sentiment_score = 0.0,
                                                    bool has_live_news = false,
                                                    const FundamentalProfile* fund = nullptr,
                                                    const std::string& horizon_label = "",
                                                    int display_calendar_days = 0,
                                                    const TreasuryYieldCurveData* yc = nullptr,
                                                    const AssetSentimentProfile* sent_prof = nullptr) {
        ForecastResult res;
        res.symbol = data.symbol;
        res.trading_days = std::max(1, trading_days);
        res.days = (display_calendar_days > 0)
            ? display_calendar_days
            : std::max(1, static_cast<int>(std::llround(res.trading_days * 365.25 / 252.0)));
        res.spot_price = (data.current_price > 0.0) ? data.current_price : 100.0;

        // Case-insensitive currency resolution
        std::string ccy_code = data.currency_code;
        std::string inferred = LiveMarketDataClient::infer_currency_code(data.symbol);
        if (ccy_code.empty() || (ccy_code == "USD" && inferred != "USD")) {
            ccy_code = inferred;
        }
        res.currency = (!data.currency_display.empty() && data.currency_code == ccy_code)
            ? data.currency_display
            : LiveMarketDataClient::currency_display_for(ccy_code, data.symbol);

        if (!horizon_label.empty()) {
            res.horizon_name = horizon_label;
        } else {
            if (res.trading_days <= 6) {
                res.horizon_name = I18n::tr(std::format("{} İş Günü (1H)", res.trading_days),
                                            std::format("{} Trd Days (1W)", res.trading_days),
                                            std::format("{} Handelstage (1W)", res.trading_days));
            } else if (res.trading_days <= 25) {
                res.horizon_name = I18n::tr(std::format("{} İş Günü (1A)", res.trading_days),
                                            std::format("{} Trd Days (1M)", res.trading_days),
                                            std::format("{} Handelstage (1M)", res.trading_days));
            } else if (res.trading_days <= 70) {
                res.horizon_name = I18n::tr(std::format("{} İş Günü (3A)", res.trading_days),
                                            std::format("{} Trd Days (3M)", res.trading_days),
                                            std::format("{} Handelstage (3M)", res.trading_days));
            } else {
                res.horizon_name = I18n::tr(std::format("{} İş Günü (Uzun)", res.trading_days),
                                            std::format("{} Trd Days (Long)", res.trading_days),
                                            std::format("{} Handelstage (Lang)", res.trading_days));
            }
        }

        const double td = static_cast<double>(res.trading_days);
        const double T = td / 252.0;
        const double sigma = std::clamp(data.annualized_volatility, 0.05, 1.60);

        // 1. Live Macro Risk-Free Carry Overlay (applies USD Treasury curve term structure cleanly without distorting local-currency momentum)
        double carry_mu = 0.0;
        if (yc != nullptr && yc->is_live && ccy_code == "USD") {
            const double rf_annual = (td <= 65.0)
                ? yc->three_month_yield
                : ((td <= 130.0) ? 0.5 * (yc->three_month_yield + yc->five_year_yield) : yc->ten_year_yield);
            if (rf_annual > 0.0) {
                carry_mu = std::clamp(0.45 * rf_annual * T, -0.05, 0.12);
            }
        }

        // 2. Causal Dual-Pillar State-Dependent BMA + Conformal Band Calibration
        const bool is_crypto = (data.instrument_type == "CRYPTOCURRENCY")
            || (data.symbol.find("-USD") != std::string::npos)
            || (data.symbol.find("-EUR") != std::string::npos);
        const bool is_fx = (data.instrument_type == "CURRENCY")
            || (data.symbol.find("=X") != std::string::npos);
        const bool is_commodity = data.is_synthetic_metal
            || (data.instrument_type == "FUTURE")
            || (data.instrument_type == "COMMODITY")
            || data.symbol.ends_with("=F")
            || (data.symbol.find("GRAM-") != std::string::npos)
            || (data.symbol.find("ALTIN") != std::string::npos)
            || (data.symbol.find("GUMUS") != std::string::npos);

        const auto tech_out = compute_technical_pillar_(data, res.spot_price, res.trading_days, is_crypto, is_fx, is_commodity);
        const double w_tech = tech_out.weight;
        const double tech_alpha_z = tech_out.alpha_z;
        res.tech_signal = tech_out.raw_tech_signal;

        // 252-Trading-Day Conformal-Calibrated Horizon Volatility
        const double vol_horizon = tech_out.has_calibrated_vol
            ? std::clamp(tech_out.calibrated_vol_horizon, 0.005, 1.60 * std::sqrt(T))
            : (sigma * std::sqrt(T));

        // 3. Live News & Sticky Event-Shock Sentiment Pillar (decays cleanly over medium horizons)
        const bool news_active = has_live_news || (std::abs(sentiment_score) > 1e-6);
        const double eff_sent = (sent_prof != nullptr && sent_prof->is_event_shock &&
                                 std::abs(sent_prof->sticky_sentiment_score) > std::abs(sentiment_score))
            ? (0.35 * sentiment_score + 0.65 * sent_prof->sticky_sentiment_score)
            : sentiment_score;
        const double sent_vol_boost = (sent_prof != nullptr && sent_prof->sent_count_log > 0.0)
            ? std::clamp(1.0 + 0.15 * std::max(0.0, sent_prof->sent_count_log - 1.0), 1.0, 1.35)
            : 1.0;
        const double sent_disp_damp = (sent_prof != nullptr)
            ? std::clamp(1.0 - 0.30 * sent_prof->sent_dispersion, 0.70, 1.0)
            : 1.0;
        const bool neg_shock = (sent_prof != nullptr && sent_prof->is_event_shock && sent_prof->sticky_sentiment_score <= -0.35)
                            || (eff_sent <= -0.55);
        const double w_news = news_active
            ? ((neg_shock ? 0.55 : 0.35) * sent_vol_boost * sent_disp_damp * std::exp(-td / 45.0))
            : 0.0;
        const double news_z = news_active ? (w_news * std::clamp(eff_sent, -1.0, 1.0)) : 0.0;

        // 4. Fundamental Quality & FAVÖK Valuation Pillar (ramps smoothly at medium/quarterly horizons)
        const bool fund_active = (fund != nullptr && fund->is_available);
        double fund_scale = 0.0;
        if (fund_active) {
            fund_scale = (res.trading_days <= 7) ? 0.08 : ((res.trading_days <= 25) ? 0.20 : 0.35);
        }
        const double fund_z = fund_active ? (fund_scale * std::clamp(fund->fundamental_score, -1.0, 1.0)) : 0.0;

        const double total_z = (w_tech * tech_alpha_z) + news_z + fund_z;

        // 5. Silahian Ch.4 Causal Regime Efficiency + MSE-Shrunk Expected Horizon Log-Return
        double regime_conf = 1.0;
        double skew_tilt = 0.0;
        if (data.historical_prices.size() >= 25) {
            const auto& px = data.historical_prices;
            const size_t n = px.size();
            const size_t lb = std::min<size_t>(60, n - 1);
            double sum_pos_sq = 0.0, sum_neg_sq = 0.0, sum_abs = 0.0, net_lr = 0.0;
            size_t pos_n = 0, neg_n = 0, crash_jumps = 0, cnt = 0;
            const double daily_sig = std::max(0.005, sigma / std::sqrt(252.0));
            for (size_t i = n - lb; i < n; ++i) {
                if (px[i - 1] > 0.0 && px[i] > 0.0) {
                    const double lr = std::log(px[i] / px[i - 1]);
                    if (i >= n - 20) {
                        net_lr += lr;
                        sum_abs += std::abs(lr);
                    }
                    if (lr >= 0.0) { sum_pos_sq += lr * lr; ++pos_n; }
                    else { sum_neg_sq += lr * lr; ++neg_n; }
                    if (lr < -2.35 * daily_sig) ++crash_jumps;
                    ++cnt;
                }
            }
            const double er = (sum_abs > 1e-10) ? std::clamp(std::abs(net_lr) / sum_abs, 0.0, 1.0) : 0.25;
            regime_conf = std::clamp(0.65 + 0.35 * std::sqrt(er), 0.65, 1.0);
            if (cnt >= 15 && pos_n > 0 && neg_n > 0) {
                const double pos_rms = std::sqrt(sum_pos_sq / static_cast<double>(pos_n));
                const double neg_rms = std::sqrt(sum_neg_sq / static_cast<double>(neg_n));
                const double tot_rms = std::max(1e-6, 0.5 * (pos_rms + neg_rms));
                const double ds_skew = (neg_rms - pos_rms) / tot_rms;
                const double jump_freq = static_cast<double>(crash_jumps) / static_cast<double>(cnt);
                skew_tilt = std::clamp(0.32 * ds_skew + 0.55 * jump_freq, -0.04, 0.16);
            }
        }
        res.regime_confidence = regime_conf;
        res.downside_tail_mult = 1.0 + skew_tilt;

        const double chop_damp = (regime_conf < 0.72) ? 0.92 : 1.0;
        double mu_horizon = std::clamp(0.42 * chop_damp * total_z, -0.55, 0.55) * vol_horizon + carry_mu;
        mu_horizon = std::clamp(mu_horizon, -1.65 * vol_horizon, carry_mu + 1.65 * vol_horizon);

        // 6. Conformal 68.27% / Silahian Ch.7 Asymmetric Heston / Jump-Tail ±1σ Cone & Cornish-Fisher VaR/CVaR (95%)
        const double bull_scale = tech_out.has_calibrated_vol
            ? tech_out.bull_band_mult
            : (1.045 * std::clamp(1.0 - 0.35 * skew_tilt, 0.90, 1.03));
        const double bear_scale = tech_out.has_calibrated_vol
            ? tech_out.bear_band_mult
            : (1.045 * std::clamp(1.0 + skew_tilt, 0.96, 1.18));
        res.target_price = res.spot_price * std::exp(mu_horizon);
        res.bull_target  = res.spot_price * std::exp(mu_horizon + bull_scale * vol_horizon);
        res.bear_support = res.spot_price * std::exp(mu_horizon - bear_scale * vol_horizon);

        const double z_cf95 = std::clamp(1.64485 + 1.45 * std::max(0.0, skew_tilt), 1.64485, 2.15);
        const double tail_vol = vol_horizon * res.downside_tail_mult;
        res.var_95_pct  = std::max(0.5, (1.0 - std::exp(std::min(0.0, mu_horizon) - z_cf95 * tail_vol)) * 100.0);
        res.cvar_95_pct = std::max(res.var_95_pct * 1.18,
                                   (1.0 - std::exp(std::min(0.0, mu_horizon) - (z_cf95 + 0.42) * tail_vol)) * 100.0);

        res.expected_return_pct = ((res.target_price / res.spot_price) - 1.0) * 100.0;
        res.bull_return_pct     = ((res.bull_target / res.spot_price) - 1.0) * 100.0;
        res.bear_return_pct     = ((res.bear_support / res.spot_price) - 1.0) * 100.0;

        // 7. Coherent Horizon Information Ratio Score (strictly sign-consistent with expected_return_pct)
        double ir_horizon = (vol_horizon > 1e-9) ? (mu_horizon / vol_horizon) : 0.0;
        res.quant_score = std::clamp(std::tanh(4.0 * ir_horizon), -1.0, 1.0);

        // 8. 5-Tier Institutional Direction Classification & Rationale
        std::string fund_clause;
        if (fund_active && res.trading_days >= 20) {
            if (fund->has_ebitda && std::isfinite(fund->ev_to_ebitda)) {
                fund_clause = I18n::tr(
                    std::format(" [Temel Not: {}, FD/FAVÖK: {:.1f}x]", fund->quality_grade, fund->ev_to_ebitda),
                    std::format(" [Fund. Grade: {}, EV/EBITDA: {:.1f}x]", fund->quality_grade, fund->ev_to_ebitda),
                    std::format(" [Fund.-Note: {}, EV/EBITDA: {:.1f}x]", fund->quality_grade, fund->ev_to_ebitda)
                );
            } else {
                fund_clause = std::format(" [Not: {}]", fund->quality_grade);
            }
        }

        if (res.quant_score >= 0.35) {
            res.direction = ForecastDirection::StrongBullish;
            res.direction_label = I18n::tr("🚀 GÜÇLÜ YUKARI (Strong Bullish)", "🚀 STRONG BULLISH", "🚀 STARK BULLISCH");
            res.rationale = I18n::tr(
                std::format("Güçlü trend/akım ve pozitif faktör bileşimi {:+.1f}% prim potansiyeline işaret ediyor{}.", res.expected_return_pct, fund_clause),
                std::format("Strong trend/flow and positive factor composite project {:+.1f}% upside{}.", res.expected_return_pct, fund_clause),
                std::format("Starker Trend und positives Faktorenprofil deuten auf {:+.1f}% Potenzial hin{}.", res.expected_return_pct, fund_clause)
            );
        } else if (res.quant_score >= 0.10) {
            res.direction = ForecastDirection::Bullish;
            res.direction_label = I18n::tr("📈 YUKARI (Bullish)", "📈 BULLISH", "📈 BULLISCH");
            res.rationale = I18n::tr(
                std::format("Kademeli pozitif getiri beklentisi ({:+.1f}%); {:.2f} {} VWAP dengesi izleniyor{}.", res.expected_return_pct, data.vwap > 0 ? data.vwap : res.spot_price, res.currency, fund_clause),
                std::format("Constructive return outlook ({:+.1f}%); tracking {:.2f} {} VWAP balance{}.", res.expected_return_pct, data.vwap > 0 ? data.vwap : res.spot_price, res.currency, fund_clause),
                std::format("Positiver Renditeausblick ({:+.1f}%); {:.2f} {} VWAP im Fokus{}.", res.expected_return_pct, data.vwap > 0 ? data.vwap : res.spot_price, res.currency, fund_clause)
            );
        } else if (res.quant_score > -0.10) {
            res.direction = ForecastDirection::Neutral;
            res.direction_label = I18n::tr("⚖️ NÖTR / KONSOLİDASYON (Neutral)", "⚖️ NEUTRAL / CONSOLIDATION", "⚖️ NEUTRAL / KONSOLIDIERUNG");
            res.rationale = I18n::tr(
                std::format("Fiyat-hacim ve haber dengesi yatay bantta ({:+.1f}%); [{:.2f} – {:.2f}] ±1σ aralığında konsolidasyon{}.", res.expected_return_pct, res.bear_support, res.bull_target, fund_clause),
                std::format("Balanced price-volume & news regime ({:+.1f}%); consolidation within [{:.2f} – {:.2f}] ±1σ band{}.", res.expected_return_pct, res.bear_support, res.bull_target, fund_clause),
                std::format("Ausgewogenes Preis-Volumen-Regime ({:+.1f}%); Konsolidierung im [{:.2f} – {:.2f}] ±1σ-Band{}.", res.expected_return_pct, res.bear_support, res.bull_target, fund_clause)
            );
        } else if (res.quant_score > -0.35) {
            res.direction = ForecastDirection::Bearish;
            res.direction_label = I18n::tr("📉 AŞAĞI (Bearish)", "📉 BEARISH", "📉 BÄRISCH");
            res.rationale = I18n::tr(
                std::format("Satış baskısı ve zayıf momentum ({:+.1f}% beklenti); {:.2f} {} (-1σ) destek bölgesi izlenmelidir{}.", res.expected_return_pct, res.bear_support, res.currency, fund_clause),
                std::format("Selling pressure and weak momentum ({:+.1f}% outlook); monitor -1σ support at {:.2f} {}{}.", res.expected_return_pct, res.bear_support, res.currency, fund_clause),
                std::format("Verkaufsdruck und schwaches Momentum ({:+.1f}%); -1σ-Unterstützung bei {:.2f} {} beachten{}.", res.expected_return_pct, res.bear_support, res.currency, fund_clause)
            );
        } else {
            res.direction = ForecastDirection::StrongBearish;
            res.direction_label = I18n::tr("🔻 GÜÇLÜ AŞAĞI (Strong Bearish)", "🔻 STRONG BEARISH", "🔻 STARK BÄRISCH");
            res.rationale = I18n::tr(
                std::format("Ağır negatif şok / dağıtım rejimi ({:+.1f}% risk); dip teyidi görülmeden acele edilmemelidir{}.", res.expected_return_pct, fund_clause),
                std::format("Severe negative shock / distribution ({:+.1f}% risk); await confirmed base formation{}.", res.expected_return_pct, fund_clause),
                std::format("Starker Abwärtsdruck ({:+.1f}% Risiko); bestätigte Bodenbildung abwarten{}.", res.expected_return_pct, fund_clause)
            );
        }

        return res;
    }

    // Backward-compatible calendar/custom-day entrypoint converting cleanly to 252-trading-day convention
    static ForecastResult forecast_for_days(const RealTimeAssetData& data,
                                            double sentiment_score,
                                            int days,
                                            const std::string& horizon_label = "",
                                            bool has_live_news = false,
                                            const FundamentalProfile* fund = nullptr,
                                            const TreasuryYieldCurveData* yc = nullptr,
                                            const AssetSentimentProfile* sent_prof = nullptr) {
        int td = calendar_to_trading_days(days);
        std::string lbl = horizon_label;
        if (lbl.empty()) {
            lbl = I18n::tr(std::format("{} Gün ({} İşG)", days, td), std::format("{}d ({} TrdD)", days, td), std::format("{}T ({} HT)", days, td));
        }
        return forecast_for_trading_days(data, td, sentiment_score, has_live_news, fund, lbl, days, yc, sent_prof);
    }

    static MultiHorizonForecast generate_multi_horizon(const RealTimeAssetData& data,
                                                       double sentiment_score,
                                                       const std::string& sentiment_label,
                                                       bool has_live_news = false,
                                                       const FundamentalProfile* fund = nullptr,
                                                       const TreasuryYieldCurveData* yc = nullptr,
                                                       const AssetSentimentProfile* sent_prof = nullptr) {
        MultiHorizonForecast multi;
        multi.symbol = data.symbol;
        multi.company_name = data.long_name.empty() ? data.symbol : data.long_name;

        std::string ccy_code = data.currency_code;
        std::string inferred = LiveMarketDataClient::infer_currency_code(data.symbol);
        if (ccy_code.empty() || (ccy_code == "USD" && inferred != "USD")) ccy_code = inferred;
        multi.currency = (!data.currency_display.empty() && data.currency_code == ccy_code)
            ? data.currency_display
            : LiveMarketDataClient::currency_display_for(ccy_code, data.symbol);

        multi.spot_price = data.current_price;
        multi.vwap = data.vwap;
        multi.annualized_volatility = data.annualized_volatility;
        multi.atr_14 = data.atr_14;
        multi.sentiment_score = sentiment_score;
        if (sent_prof != nullptr) {
            multi.sticky_sentiment_score = sent_prof->sticky_sentiment_score;
            multi.sent_strength = sent_prof->sent_strength;
            multi.sent_dispersion = sent_prof->sent_dispersion;
            multi.is_event_shock = sent_prof->is_event_shock;
        } else {
            multi.sticky_sentiment_score = sentiment_score;
        }
        multi.sentiment_label = sentiment_label;
        multi.is_live = data.is_live;
        multi.has_live_news = has_live_news;
        multi.asset_snapshot = data;

        if (fund != nullptr) {
            multi.has_fundamentals_card = true;
            multi.fundamentals = *fund;
            if (!fund->company_name.empty()) multi.company_name = fund->company_name;
        }
        if (yc != nullptr) {
            multi.has_yield_curve = true;
            multi.yield_curve = *yc;
        }

        // Standard Institutional Horizons: 5 Trading Days (1W), 21 Trading Days (1M), 63 Trading Days (3M)
        multi.horizons.push_back(forecast_for_trading_days(
            data, 5, sentiment_score, has_live_news, fund,
            I18n::tr("1 Hafta (5 İşG)", "1 Week (5 TrdD)", "1 Woche (5 HT)"), 7, yc, sent_prof));
        multi.horizons.push_back(forecast_for_trading_days(
            data, 21, sentiment_score, has_live_news, fund,
            I18n::tr("1 Ay (21 İşG)", "1 Month (21 TrdD)", "1 Monat (21 HT)"), 30, yc, sent_prof));
        multi.horizons.push_back(forecast_for_trading_days(
            data, 63, sentiment_score, has_live_news, fund,
            I18n::tr("3 Ay (63 İşG)", "3 Months (63 TrdD)", "3 Monate (63 HT)"), 90, yc, sent_prof));

        return multi;
    }

    static void render_forecast_matrix(const MultiHorizonForecast& multi) {
        auto& te = ThemeEngine::instance();
        const auto& pal = te.palette();

        if (!multi.is_live) {
            std::cout << "\n" << pal.red_rgb
                      << I18n::tr("  ╔════════════════════════════════════════════════════════════════════════════╗\n"
                                  "  ║ ⚠️ UYARI: CANLI VERİ ALINAMADI — ÇEVRİMDIŞI SİMÜLASYON VERİSİ GÖSTERİLİYOR ║\n"
                                  "  ╚════════════════════════════════════════════════════════════════════════════╝\n",
                                  "  ╔════════════════════════════════════════════════════════════════════════════╗\n"
                                  "  ║ ⚠️ WARNING: LIVE FEED OFFLINE — DISPLAYING SIMULATED FALLBACK DATA         ║\n"
                                  "  ╚════════════════════════════════════════════════════════════════════════════╝\n",
                                  "  ╔════════════════════════════════════════════════════════════════════════════╗\n"
                                  "  ║ ⚠️ WARNUNG: KEINE LIVE-DATEN — OFFLINE-SIMULATIONSDATEN WERDEN ANGEZEIGT   ║\n"
                                  "  ╚════════════════════════════════════════════════════════════════════════════╝\n")
                      << pal.reset_code;
        }

        std::string hdr = I18n::tr(
            std::format("║  🎯 {} HEDEF FİYAT & ZAMAN DİLİMLERİNE GÖRE YÖN TAHMİN MATRİSİ", multi.symbol),
            std::format("║  🎯 {} TARGET PRICE & MULTI-HORIZON DIRECTION FORECAST MATRIX", multi.symbol),
            std::format("║  🎯 {} ZIELKURS & MULTI-HORIZONT-RICHTUNGSPROGNOSE-MATRIX", multi.symbol)
        );
        int pad = std::max(0, 79 - ThemeEngine::utf8_visible_length(hdr));

        std::cout << "\n" << pal.glow_rgb;
        std::cout << "╔══════════════════════════════════════════════════════════════════════════════╗\n";
        std::cout << hdr << std::string(static_cast<size_t>(pad), ' ') << "║\n";
        std::cout << "╠══════════════════════════════════════════════════════════════════════════════╣\n";
        std::cout << pal.reset_code;

        std::string feed_badge = multi.is_live
            ? (pal.green_rgb + I18n::tr("[CANLI PİYASA VERİSİ]", "[LIVE MARKET FEED]", "[LIVE-MARKTDATEN]") + pal.reset_code)
            : (pal.red_rgb + I18n::tr("[ÇEVRİMDIŞI]", "[OFFLINE]", "[OFFLINE]") + pal.reset_code);

        std::cout << std::format("   {:<26}: {}{:.2f} {}{}  {}\n",
                                 I18n::tr("Anlık Spot Fiyat", "Current Spot Price", "Aktueller Kassakurs"),
                                 pal.glow_rgb, multi.spot_price, multi.currency, pal.reset_code, feed_badge);
        std::cout << std::format("   {:<26}: {:.2f} {}  (Sapma: {:+.2f}%)\n",
                                 I18n::tr("22-İşG Kurumsal VWAP", "22-Day Institutional VWAP", "22-Tage Institutioneller VWAP"),
                                 multi.vwap, multi.currency,
                                 (multi.vwap > 0.0) ? ((multi.spot_price - multi.vwap) / multi.vwap * 100.0) : 0.0);
        if (multi.atr_14 > 0.0) {
            std::cout << std::format("   {:<26}: %{:.2f}  │  14-Gün OHLC ATR: {:.2f} {} (%{:.2f})\n",
                                     I18n::tr("Yıllık Volatilite (EWMA)", "Annualized Vol (EWMA)", "Annualisierte Volatilität"),
                                     multi.annualized_volatility * 100.0,
                                     multi.atr_14, multi.currency,
                                     (multi.spot_price > 0.0) ? (multi.atr_14 / multi.spot_price * 100.0) : 0.0);
        } else {
            std::cout << std::format("   {:<26}: %{:.2f}\n",
                                     I18n::tr("Yıllıklandırılmış Vol.", "Annualized Volatility", "Annualisierte Volatilität"),
                                     multi.annualized_volatility * 100.0);
        }
        std::cout << std::format("   {:<26}: {}{:+.2f}{} ({})\n",
                                 I18n::tr("Canlı Haber Sentimeli", "Live News Sentiment", "Live-News-Sentiment"),
                                 pal.glow_rgb, multi.sentiment_score, pal.reset_code, multi.sentiment_label);
        if (multi.has_live_news) {
            std::string shock_tag = multi.is_event_shock
                ? (pal.red_rgb + I18n::tr("  ⚡ OLAY ŞOKU AKTİF", "  ⚡ EVENT SHOCK ACTIVE", "  ⚡ EREIGNIS-SCHOCK") + pal.reset_code)
                : "";
            std::cout << std::format("   {:<26}: {:+.2f} │ Güç: {:+.2f} │ Dağılım σ: {:.2f}{}\n",
                                     I18n::tr("Yapışkan Hafıza (2-Akım)", "Sticky Memory (2-Stream)", "Sticky-Speicher (2-Strom)"),
                                     multi.sticky_sentiment_score,
                                     multi.sent_strength,
                                     multi.sent_dispersion,
                                     shock_tag);
        }

        if (multi.has_fundamentals_card && !multi.fundamentals.summary_line.empty()) {
            std::cout << std::format("   {:<26}: {}\n",
                                     I18n::tr("Temel / FAVÖK Özeti", "Fundamental / EBITDA", "Fundamental / EBITDA"),
                                     multi.fundamentals.summary_line);
        }

        std::cout << pal.glow_rgb;
        std::cout << "╟──────────────────────────────────────────────────────────────────────────────╢\n";
        std::string col_hdr = I18n::tr(
            "║ VADE DİLİMİ         YÖN TAHMİNİ           HEDEF FİYAT     BOĞA (+1σ)  AYI (-1σ)║",
            "║ TIME HORIZON        DIRECTION FORECAST    TARGET PRICE    BULL (+1σ)  BEAR (-1σ)║",
            "║ ZEITHORIZONT        TREND-PROGNOSE        ZIELKURS        BULL (+1σ)  BÄR (-1σ) ║"
        );
        std::cout << col_hdr << "\n";
        std::cout << "╟──────────────────────────────────────────────────────────────────────────────╢\n";
        std::cout << pal.reset_code;

        for (const auto& h : multi.horizons) {
            std::string dir_short;
            std::string dir_color = pal.base_rgb;
            if (h.direction == ForecastDirection::StrongBullish) {
                dir_short = I18n::tr("🚀 GÜÇLÜ YUKARI", "🚀 STRONG BULLISH", "🚀 STARK BULLISCH");
                dir_color = pal.green_rgb;
            } else if (h.direction == ForecastDirection::Bullish) {
                dir_short = I18n::tr("📈 YUKARI", "📈 BULLISH", "📈 BULLISCH");
                dir_color = pal.glow_rgb;
            } else if (h.direction == ForecastDirection::Neutral) {
                dir_short = I18n::tr("⚖️ NÖTR / YATAY", "⚖️ NEUTRAL / RANGE", "⚖️ NEUTRAL/SEITW");
                dir_color = pal.dim_rgb;
            } else if (h.direction == ForecastDirection::Bearish) {
                dir_short = I18n::tr("📉 AŞAĞI", "📉 BEARISH", "📉 BÄRISCH");
                dir_color = pal.base_rgb;
            } else {
                dir_short = I18n::tr("🔻 GÜÇLÜ AŞAĞI", "🔻 STRONG BEARISH", "🔻 STARK BÄRISCH");
                dir_color = pal.red_rgb;
            }

            std::string col1 = ThemeEngine::pad_right(h.horizon_name, 19);
            std::string col2 = ThemeEngine::pad_right(dir_short, 21);
            std::string target_str = std::format("{:.2f} ({:+5.1f}%)", h.target_price, h.expected_return_pct);
            std::string bull_str   = std::format("{:.2f}", h.bull_target);
            std::string bear_str   = std::format("{:.2f}", h.bear_support);

            std::cout << std::format("  {} {}{}{} {:<16} {:<11} {:<10}\n",
                                     col1, dir_color, col2, pal.reset_code,
                                     target_str, bull_str, bear_str);
        }

        std::cout << pal.glow_rgb;
        std::cout << "╠══════════════════════════════════════════════════════════════════════════════╣\n";
        std::string rat_hdr = I18n::tr(
            "║  🔍 VADELERE GÖRE AYRINTILI QUANT GEREKÇELERİ (2-YILLIK KONFORMAL & BAYESYEN KALİBRASYON)",
            "║  🔍 DETAILED QUANT RATIONALE BY HORIZON (2-YEAR CONFORMAL & BAYESIAN CALIBRATED)",
            "║  🔍 DETAILLIERTE QUANT-BEGRÜNDUNG NACH HORIZONT (2-JAHRES-KONFORMAL & BAYES-KALIBRIERT)"
        );
        int rpad = std::max(0, 79 - ThemeEngine::utf8_visible_length(rat_hdr));
        std::cout << rat_hdr << std::string(static_cast<size_t>(rpad), ' ') << "║\n";
        std::cout << "╠══════════════════════════════════════════════════════════════════════════════╣\n";
        std::cout << pal.reset_code;

        for (const auto& h : multi.horizons) {
            std::cout << std::format("   • {}{}{} [{:+.2f}]: {}\n", pal.glow_rgb, h.horizon_name, pal.reset_code, h.quant_score, h.rationale);
        }
        if (!multi.horizons.empty()) {
            const auto& h_ref = multi.horizons.front();
            std::cout << std::format("   • {}{}{}: Conf %{:.0f} │ Kuyruk Çarpanı {:.2f}x │ {}G %95 VaR: -%{:.2f} │ CVaR: -%{:.2f}\n",
                                     pal.glow_rgb,
                                     I18n::tr("Silahian Ch.4/7 Risk (1H)", "Silahian Ch.4/7 Risk (1W)", "Silahian Ch.4/7 Risiko (1W)"),
                                     pal.reset_code,
                                     h_ref.regime_confidence * 100.0,
                                     h_ref.downside_tail_mult,
                                     h_ref.trading_days,
                                     h_ref.var_95_pct,
                                     h_ref.cvar_95_pct);
            if (multi.horizons.size() >= 2) {
                const auto& h_1m = multi.horizons[1];
                std::cout << std::format("   • {}{}{}: Conf %{:.0f} │ Kuyruk Çarpanı {:.2f}x │ {}G %95 VaR: -%{:.2f} │ CVaR: -%{:.2f}\n",
                                         pal.glow_rgb,
                                         I18n::tr("Silahian Ch.4/7 Risk (1A)", "Silahian Ch.4/7 Risk (1M)", "Silahian Ch.4/7 Risiko (1M)"),
                                         pal.reset_code,
                                         h_1m.regime_confidence * 100.0,
                                         h_1m.downside_tail_mult,
                                         h_1m.trading_days,
                                         h_1m.var_95_pct,
                                         h_1m.cvar_95_pct);
            }
        }

        std::cout << pal.glow_rgb;
        std::cout << "╚══════════════════════════════════════════════════════════════════════════════╝\n" << pal.reset_code;

        // Render Additional Fundamental / FAVÖK (or Commodity/ETF Macro) Card automatically when attached!
        if (multi.has_fundamentals_card) {
            FundamentalEngine::render_fundamental_card(
                multi.fundamentals,
                multi.asset_snapshot,
                multi.has_yield_curve ? &multi.yield_curve : nullptr
            );
        }
    }

    // Public causal feature inspector used by Look-Ahead Leakage & Causality Auditor
    static CausalFeatureSnapshot inspect_causal_features_at(const RealTimeAssetData& data,
                                                            size_t bar_idx,
                                                            int trading_days = 5) {
        CausalFeatureSnapshot snap;
        const auto& P = data.historical_prices;
        if (P.size() < 25 || bar_idx < 25 || bar_idx >= P.size()) return snap;
        const bool is_crypto = (data.instrument_type == "CRYPTOCURRENCY")
            || (data.symbol.find("-USD") != std::string::npos)
            || (data.symbol.find("-EUR") != std::string::npos);
        const auto fb = extract_causal_features_(P, data.historical_opens, data.historical_highs, data.historical_lows, data.historical_volumes);
        snap.rev5 = fb.rev5[bar_idx];
        snap.rev10 = fb.rev10[bar_idx];
        snap.mom20 = fb.mom20[bar_idx];
        snap.mom60 = fb.mom60[bar_idx];
        snap.rsi_rev = fb.rsi_rev[bar_idx];
        snap.er20 = fb.er20[bar_idx];
        snap.flow10 = fb.flow10[bar_idx];
        snap.clv3 = fb.clv3[bar_idx];
        snap.vsp = fb.vsp[bar_idx];
        snap.sig_d = fb.sig_d[bar_idx];
        const double td = static_cast<double>(std::max(1, trading_days));
        const double w_short = std::exp(-std::max(0.0, td - 5.0) / 10.0);
        const double rev_val = w_short * fb.sig_rev_short[bar_idx] + (1.0 - w_short) * fb.sig_rev_med[bar_idx];
        if (is_crypto) {
            snap.composite = fb.sig_mom[bar_idx];
        } else {
            const double w_m = std::clamp(0.50 + 0.20 * fb.vr_score[bar_idx] + 0.15 * (1.0 - w_short), 0.25, 0.85);
            snap.composite = w_m * fb.sig_mom[bar_idx] + (1.0 - w_m) * rev_val + 0.10 * fb.struct_trend[bar_idx];
        }
        snap.valid = true;
        return snap;
    }

private:
    struct CausalFeatures_ {
        std::vector<double> sig_d;          // Causal blended daily Garman-Klass/EWMA volatility
        std::vector<double> sig_fast;       // Fast EWMA(0.88) daily volatility
        std::vector<double> sig_slow;       // Slow EWMA(0.96) daily volatility
        std::vector<double> rev5;           // Normalized 5-bar short-term reversal
        std::vector<double> rev10;          // Normalized 10-bar reversal
        std::vector<double> rsi_rev;        // Mean-reverting RSI(14) z-transform
        std::vector<double> clv3;           // 3-bar Close Location Value (buying/selling climax)
        std::vector<double> flow10;         // 10-bar volume-weighted accumulation/climax flow
        std::vector<double> mom20;          // Vol-normalized 20-bar trend
        std::vector<double> mom60;          // Vol-normalized 60-bar trend
        std::vector<double> vsp;            // Log short-to-long volatility ratio log(sig_fast/sig_slow)
        std::vector<double> er20;           // 20-bar Kaufman efficiency ratio |net| / sum(|lr|)
        std::vector<double> sig_mom;        // Intermediate momentum & MA/channel structure pillar
        std::vector<double> sig_rev_short;  // Short-horizon mean-reversion + climax pillar
        std::vector<double> sig_rev_med;    // Medium-horizon mean-reversion pillar
        std::vector<double> struct_trend;   // Slow structural trend state (SMA50, SMA20/50, r20)
        std::vector<double> vr_score;       // Multi-lag Lo-MacKinlay Variance Ratio VR(5)/VR(10) tilt
        std::vector<double> dd60;           // Vol-normalized log drawdown from trailing 60-bar peak
        std::vector<double> lt_trend;       // Causal secular trend anchor (150-bar SMA & 120-bar trend)
        std::vector<double> fast_trend;     // Fast trend component (20d ret, 50d SMA, 60d drawdown)
        std::vector<double> slow_trend;     // Slow multi-scale TSMOM (60d/120d ret & 150d SMA)
    };

    /// Extracts strictly causal per-bar technical indicators and volatility without future leakage.
    static CausalFeatures_ extract_causal_features_(const std::vector<double>& P,
                                                    const std::vector<double>& O,
                                                    const std::vector<double>& H,
                                                    const std::vector<double>& L,
                                                    const std::vector<double>& V) {
        const size_t n = P.size();
        CausalFeatures_ f;
        const double init_sd = 0.20 / std::sqrt(252.0);
        f.sig_d.assign(n, init_sd);
        f.sig_fast.assign(n, init_sd);
        f.sig_slow.assign(n, init_sd);
        f.rev5.assign(n, 0.0);
        f.rev10.assign(n, 0.0);
        f.rsi_rev.assign(n, 0.0);
        f.clv3.assign(n, 0.0);
        f.flow10.assign(n, 0.0);
        f.mom20.assign(n, 0.0);
        f.mom60.assign(n, 0.0);
        f.vsp.assign(n, 0.0);
        f.er20.assign(n, 0.25);
        f.sig_mom.assign(n, 0.0);
        f.sig_rev_short.assign(n, 0.0);
        f.sig_rev_med.assign(n, 0.0);
        f.struct_trend.assign(n, 0.0);
        f.vr_score.assign(n, 0.0);
        f.dd60.assign(n, 0.0);
        f.lt_trend.assign(n, 0.0);
        f.fast_trend.assign(n, 0.0);
        f.slow_trend.assign(n, 0.0);
        if (n < 25) return f;

        std::vector<double> lr1(n, 0.0), rsi(n, 50.0), clv(n, 0.0);
        double ewma_f = 0.00025, ewma_s = 0.00025, ag = 0.0, al = 0.0;
        const bool has_open = (O.size() == n);
        const bool has_hl = (H.size() == n && L.size() == n);
        const bool has_vol = (V.size() == n);
        const double gk_coeff = 2.0 * std::log(2.0) - 1.0;

        for (size_t i = 1; i < n; ++i) {
            if (P[i - 1] > 0.0 && P[i] > 0.0) {
                lr1[i] = std::log(P[i] / P[i - 1]);
                double v_bar = lr1[i] * lr1[i];
                if (has_hl && H[i] > L[i] && L[i] > 0.0) {
                    const double hi = std::max(H[i], P[i]);
                    const double lo = std::max(std::min(L[i], P[i]), 1e-9);
                    const double hl = std::log(hi / lo);
                    const double co = (has_open && O[i] > 0.0) ? std::log(P[i] / O[i]) : 0.0;
                    const double gk = std::max(0.0, 0.5 * hl * hl - gk_coeff * co * co);
                    if (gk > 0.0) {
                        v_bar = 0.70 * v_bar + 0.30 * std::max(gk, 0.75 * v_bar);
                    }
                }
                if (i == 1) {
                    ewma_f = ewma_s = std::max(v_bar, 1e-6);
                } else {
                    ewma_f = 0.88 * ewma_f + 0.12 * v_bar;
                    ewma_s = 0.96 * ewma_s + 0.04 * v_bar;
                }
            }
            f.sig_fast[i] = std::clamp(std::sqrt(ewma_f), 0.003, 0.12);
            f.sig_slow[i] = std::clamp(std::sqrt(ewma_s), 0.003, 0.12);
            f.sig_d[i] = 0.55 * f.sig_fast[i] + 0.45 * f.sig_slow[i];

            const double df = P[i] - P[i - 1];
            const double g = (df > 0.0) ? df : 0.0;
            const double l = (df < 0.0) ? -df : 0.0;
            if (i <= 14) {
                ag += g / 14.0;
                al += l / 14.0;
            } else {
                ag = (ag * 13.0 + g) / 14.0;
                al = (al * 13.0 + l) / 14.0;
            }
            if (i >= 14) {
                rsi[i] = (al < 1e-12) ? 100.0 : (100.0 - 100.0 / (1.0 + ag / al));
            }
            if (has_hl && H[i] > L[i] + 1e-9) {
                clv[i] = ((P[i] - L[i]) - (H[i] - P[i])) / (H[i] - L[i]);
            }
        }

        for (size_t i = 20; i < n; ++i) {
            const double sd = f.sig_d[i];
            double net20 = 0.0, abs20 = 0.0, obv10 = 0.0, vsum10 = 0.0, sum20 = 0.0;
            for (size_t j = i - 19; j <= i; ++j) {
                net20 += lr1[j];
                abs20 += std::abs(lr1[j]);
                sum20 += P[j];
                if (j >= i - 9) {
                    const double vj = (has_vol && V[j] > 0.0) ? V[j] : 1.0;
                    obv10 += clv[j] * vj;
                    vsum10 += vj;
                }
            }
            f.er20[i] = (abs20 > 1e-10) ? std::clamp(std::abs(net20) / abs20, 0.0, 1.0) : 0.25;

            const double r5 = (P[i] > 0.0 && P[i - 5] > 0.0) ? (std::log(P[i] / P[i - 5]) / (sd * std::sqrt(5.0))) : 0.0;
            const double r10 = (P[i] > 0.0 && P[i - 10] > 0.0) ? (std::log(P[i] / P[i - 10]) / (sd * std::sqrt(10.0))) : 0.0;
            const double r20 = (P[i] > 0.0 && P[i - 20] > 0.0) ? (std::log(P[i] / P[i - 20]) / (sd * std::sqrt(20.0))) : 0.0;

            f.rev5[i] = std::tanh(-r5 * 0.75);
            f.rev10[i] = std::tanh(-r10 * 0.75);
            const double rev20 = std::tanh(-r20 * 0.75);
            f.rsi_rev[i] = std::tanh(-(rsi[i] - 50.0) / 18.0);
            f.mom20[i] = std::tanh(r20);

            const size_t lb60 = std::min<size_t>(60, i);
            if (P[i] > 0.0 && P[i - lb60] > 0.0) {
                f.mom60[i] = std::tanh(std::log(P[i] / P[i - lb60]) / (sd * std::sqrt(static_cast<double>(lb60))));
            }
            f.flow10[i] = (vsum10 > 0.0) ? std::tanh(2.5 * obv10 / vsum10) : 0.0;
            f.clv3[i] = (clv[i] + clv[i - 1] + clv[i - 2]) / 3.0;
            f.vsp[i] = std::tanh(std::log(f.sig_fast[i] / f.sig_slow[i]) * 2.0);

            const double sma20 = sum20 / 20.0;
            const size_t lb50 = std::min<size_t>(50, i + 1);
            double sum50 = 0.0;
            for (size_t j = i + 1 - lb50; j <= i; ++j) sum50 += P[j];
            const double sma50 = sum50 / static_cast<double>(lb50);

            const double ma20_dist = (P[i] > 0.0 && sma20 > 0.0) ? (std::log(P[i] / sma20) / (sd * std::sqrt(10.0))) : 0.0;
            const double ma50_dist = (P[i] > 0.0 && sma50 > 0.0) ? (std::log(P[i] / sma50) / (sd * std::sqrt(20.0))) : 0.0;
            const double ma_cross  = (sma20 > 0.0 && sma50 > 0.0) ? (std::log(sma20 / sma50) / (sd * std::sqrt(20.0))) : 0.0;

            const size_t lb40 = std::min<size_t>(40, i + 1);
            double hi40 = has_hl ? H[i] : P[i];
            double lo40 = has_hl ? L[i] : P[i];
            for (size_t j = i + 1 - lb40; j <= i; ++j) {
                const double hj = has_hl ? H[j] : P[j];
                const double lj = has_hl ? L[j] : P[j];
                if (hj > hi40) hi40 = hj;
                if (lj < lo40) lo40 = lj;
            }
            const double ch40 = 2.0 * (P[i] - lo40) / std::max(hi40 - lo40, 1e-9) - 1.0;

            f.sig_mom[i] = 0.25 * std::tanh(r10 * 0.85) + 0.30 * std::tanh(r20 * 0.85)
                         + 0.20 * std::tanh(ma20_dist * 0.9) + 0.15 * std::tanh(ma_cross * 1.1) + 0.10 * ch40;
            f.sig_rev_short[i] = 0.40 * f.rev5[i] + 0.20 * f.rev10[i] + 0.25 * f.rsi_rev[i]
                               - 0.10 * f.clv3[i] - 0.05 * f.flow10[i];
            f.sig_rev_med[i]   = 0.30 * f.rev10[i] + 0.40 * rev20 + 0.30 * f.rsi_rev[i];
            f.struct_trend[i]  = std::tanh(0.40 * ma50_dist + 0.35 * ma_cross + 0.25 * r20);

            double pk60 = P[i];
            for (size_t j = i + 1 - lb60; j <= i; ++j) {
                if (P[j] > pk60) pk60 = P[j];
            }
            f.dd60[i] = (P[i] > 0.0 && pk60 > 0.0) ? (std::log(P[i] / pk60) / (sd * std::sqrt(20.0))) : 0.0;

            const double r60_raw = (P[i] > 0.0 && P[i - lb60] > 0.0)
                ? (std::log(P[i] / P[i - lb60]) / (sd * std::sqrt(static_cast<double>(lb60))))
                : 0.0;
            const size_t lb120 = std::min<size_t>(120, i);
            const double r120_raw = (P[i] > 0.0 && P[i - lb120] > 0.0)
                ? (std::log(P[i] / P[i - lb120]) / (sd * std::sqrt(static_cast<double>(lb120))))
                : 0.0;
            const size_t lb150 = std::min<size_t>(150, i + 1);
            double sum150 = 0.0;
            for (size_t j = i + 1 - lb150; j <= i; ++j) sum150 += P[j];
            const double sma150 = sum150 / static_cast<double>(lb150);
            const double ma150_dist = (P[i] > 0.0 && sma150 > 0.0)
                ? (std::log(P[i] / sma150) / (sd * std::sqrt(50.0)))
                : 0.0;

            f.fast_trend[i] = std::tanh(0.45 * r20 + 0.35 * ma50_dist + 0.20 * f.dd60[i]);
            f.slow_trend[i] = std::tanh(0.35 * r60_raw + 0.30 * r120_raw + 0.35 * ma150_dist);
            f.lt_trend[i] = f.slow_trend[i];

            // Multi-lag causal Lo-MacKinlay Variance Ratio VR(5) & VR(10)
            const size_t lb_vr = std::min<size_t>(140, i);
            if (lb_vr >= 35) {
                double v1 = 0.0, v5 = 0.0, v10 = 0.0;
                for (size_t j = i - lb_vr + 1; j <= i; ++j) {
                    v1 += lr1[j] * lr1[j];
                }
                v1 /= static_cast<double>(lb_vr);
                for (size_t j = i - lb_vr + 5; j <= i; ++j) {
                    if (P[j] > 0.0 && P[j - 5] > 0.0) {
                        const double d5 = std::log(P[j] / P[j - 5]);
                        v5 += d5 * d5;
                    }
                }
                v5 /= static_cast<double>(lb_vr - 4);
                for (size_t j = i - lb_vr + 10; j <= i; ++j) {
                    if (P[j] > 0.0 && P[j - 10] > 0.0) {
                        const double d10 = std::log(P[j] / P[j - 10]);
                        v10 += d10 * d10;
                    }
                }
                v10 /= static_cast<double>(lb_vr - 9);
                const double vr5 = v5 / std::max(5.0 * v1, 1e-10);
                const double vr10 = v10 / std::max(10.0 * v1, 1e-10);
                const double vr_blend = 0.55 * vr5 + 0.45 * vr10;
                f.vr_score[i] = std::clamp((vr_blend - 1.0) * 2.5, -1.0, 1.0);
            }
        }
        return f;
    }

    static double weighted_quantile_(std::vector<std::pair<double, double>>& vw, double q) {
        if (vw.empty()) return 1.0;
        std::sort(vw.begin(), vw.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        double tot = 0.0;
        for (const auto& [v, w] : vw) tot += w;
        if (tot <= 0.0) return 1.0;
        const double target = q * tot;
        double acc = 0.0;
        for (const auto& [v, w] : vw) {
            acc += w;
            if (acc >= target) return v;
        }
        return vw.back().first;
    }

    struct TechPillarOutput_ {
        double alpha_z{0.0};
        double weight{1.0};
        double raw_tech_signal{0.0};
        bool has_calibrated_vol{false};
        double calibrated_vol_horizon{0.0};
        double bull_band_mult{0.98};
        double bear_band_mult{1.02};
    };

    /// Dual-pillar state-dependent causal BMA + conformal 68.27% quantile band calibration.
    static TechPillarOutput_ compute_technical_pillar_(const RealTimeAssetData& data,
                                                       double spot,
                                                       int trading_days,
                                                       bool is_crypto,
                                                       bool is_fx,
                                                       bool is_commodity) {
        TechPillarOutput_ out;
        const auto& P_raw = data.historical_prices;
        if (P_raw.size() < 5) {
            out.weight = 0.25;
            if (data.vwap > 0.0 && spot > 0.0) {
                const double vwap_dev = (spot - data.vwap) / data.vwap;
                const double sig_d = std::max(1e-4, data.annualized_volatility / std::sqrt(252.0));
                const double vwap_z = vwap_dev / (sig_d * std::sqrt(10.0));
                out.alpha_z = std::clamp(-0.35 * std::tanh(vwap_z * 0.5), -1.0, 1.0);
                out.raw_tech_signal = std::clamp(std::tanh(2.2 * out.alpha_z), -1.0, 1.0);
            }
            return out;
        }

        // Incorporate live intraday spot without mutating caller snapshot or copying when already aligned
        const bool need_spot_append = (spot > 0.0 && P_raw.back() > 0.0 && std::abs(spot - P_raw.back()) > P_raw.back() * 1e-4);
        std::vector<double> P_buf, O_buf, H_buf, L_buf, V_buf;
        if (need_spot_append) {
            P_buf = P_raw;
            P_buf.push_back(spot);
            if (data.historical_opens.size() == P_raw.size()) {
                O_buf = data.historical_opens;
                O_buf.push_back(P_raw.back());
            }
            if (data.historical_highs.size() == P_raw.size() && data.historical_lows.size() == P_raw.size()) {
                H_buf = data.historical_highs;
                L_buf = data.historical_lows;
                H_buf.push_back(std::max(H_buf.back(), spot));
                L_buf.push_back(std::min(L_buf.back(), spot));
            }
            if (data.historical_volumes.size() == P_raw.size()) {
                V_buf = data.historical_volumes;
                V_buf.push_back(V_buf.empty() ? 1.0 : V_buf.back());
            }
        }
        const std::vector<double>& P = need_spot_append ? P_buf : P_raw;
        const std::vector<double>& O = need_spot_append ? O_buf : data.historical_opens;
        const std::vector<double>& H = need_spot_append ? H_buf : data.historical_highs;
        const std::vector<double>& L = need_spot_append ? L_buf : data.historical_lows;
        const std::vector<double>& V = need_spot_append ? V_buf : data.historical_volumes;
        const size_t n = P.size();
        const size_t t = n - 1;
        out.weight = 1.0;

        // Short histories (< 25 bars): simple momentum fallback
        if (n < 25) {
            const double r_short = (P[0] > 0.0) ? std::log(spot / P[0]) : 0.0;
            out.alpha_z = std::clamp(0.15 * std::tanh(r_short * 3.0), -0.35, 0.35);
            out.raw_tech_signal = std::clamp(std::tanh(2.2 * out.alpha_z), -1.0, 1.0);
            return out;
        }

        const auto fb = extract_causal_features_(P, O, H, L, V);
        const bool is_macro_trend = is_crypto || is_fx || is_commodity;
        const int h = std::max(1, trading_days);
        const double td = static_cast<double>(h);
        const double w_short = std::exp(-std::max(0.0, td - 5.0) / 10.0);
        auto rev_at = [&](size_t s) -> double {
            return w_short * fb.sig_rev_short[s] + (1.0 - w_short) * fb.sig_rev_med[s];
        };
        auto mom_at = [&](size_t s) -> double {
            const double ft = fb.fast_trend[s];
            const double st = fb.slow_trend[s];
            if (is_macro_trend) {
                double sm = 0.55 * ft + 0.45 * st;
                if (ft < -0.25 && fb.dd60[s] < -1.0) sm = std::min(sm, ft);
                return sm;
            }
            const double w_slow = 0.35 * w_short + 0.72 * (1.0 - w_short);
            double sm = (1.0 - w_slow) * ft + w_slow * st;
            if (st < -0.15 && ft < 0.0) sm = std::min(sm, -0.35);
            return sm;
        };

        const double raw_vol_h = fb.sig_d[t] * std::sqrt(td);
        const size_t h_sz = static_cast<size_t>(h);
        const size_t s_max = (t > h_sz) ? (t - h_sz) : 0;
        const size_t s_min = (s_max > 260) ? (s_max - 260) : 25;

        const double decay_ic = std::log(2.0) / 140.0;
        const double decay_vol = std::log(2.0) / 70.0;

        double sw = 0.0, sy = 0.0, syy = 0.0;
        double sx[2] = {0.0, 0.0}, sxx[2] = {0.0, 0.0}, sxy[2] = {0.0, 0.0};
        std::vector<std::pair<double, double>> abs_z_w, neg_res_w, pos_res_w;

        if (t > h_sz && s_max >= s_min + 8) {
            const size_t cnt_est = s_max - s_min + 1;
            abs_z_w.reserve(cnt_est);
            neg_res_w.reserve(cnt_est);
            pos_res_w.reserve(cnt_est);
            for (size_t s = s_min; s <= s_max; ++s) {
                if (P[s] <= 0.0 || P[s + h_sz] <= 0.0) continue;
                const double vh_s = std::max(1e-4, fb.sig_d[s] * std::sqrt(td));
                const double lr_h = std::log(P[s + h_sz] / P[s]);
                const double z_raw = lr_h / vh_s;
                const double z_cl = std::clamp(z_raw, -2.5, 2.5);
                const double age = static_cast<double>(s_max - s);
                const double w_ic = std::exp(-age * decay_ic);
                const double w_vol = std::exp(-age * decay_vol);

                abs_z_w.emplace_back(std::min(std::abs(z_raw), 3.5), w_vol);
                if (z_raw < 0.0) neg_res_w.emplace_back(std::min(-z_raw, 3.5), w_vol);
                else pos_res_w.emplace_back(std::min(z_raw, 3.5), w_vol);

                const double f0 = mom_at(s);
                const double f1 = rev_at(s);
                sw += w_ic;
                sy += w_ic * z_cl;
                syy += w_ic * z_cl * z_cl;
                sx[0] += w_ic * f0; sxx[0] += w_ic * f0 * f0; sxy[0] += w_ic * f0 * z_cl;
                sx[1] += w_ic * f1; sxx[1] += w_ic * f1 * f1; sxy[1] += w_ic * f1 * z_cl;
            }
        }

        // 1. Causal Conformal 68.27% Quantile Band Calibration + Black/Heston Breakdown Leverage
        double vol_scale = 1.0;
        double bull_extra = 0.98;
        double bear_extra = 1.02;
        if (abs_z_w.size() >= 12) {
            const double q68 = weighted_quantile_(abs_z_w, 0.6827);
            const double n_eff_v = static_cast<double>(abs_z_w.size()) / std::max(1.0, td * 0.45);
            const double w_cal = n_eff_v / (n_eff_v + 5.0);
            vol_scale = std::clamp(w_cal * q68 + (1.0 - w_cal) * 1.0, 0.80, 1.55);
            if (neg_res_w.size() >= 5 && pos_res_w.size() >= 5) {
                const double q_neg = weighted_quantile_(neg_res_w, 0.6827);
                const double q_pos = weighted_quantile_(pos_res_w, 0.6827);
                const double tot_q = std::max(0.2, 0.5 * (q_neg + q_pos));
                bear_extra = std::clamp(1.0 + 0.35 * (q_neg - q_pos) / tot_q, 0.92, 1.24);
                bull_extra = std::clamp(1.0 - 0.30 * (q_neg - q_pos) / tot_q, 0.85, 1.14);
            }
        }
        if (fb.struct_trend[t] < -0.15 && fb.dd60[t] < -0.8) {
            const double stress = std::min(1.0, (-fb.struct_trend[t] - 0.15) * 1.2 + (-fb.dd60[t] - 0.8) * 0.25);
            bear_extra = std::min(1.42, bear_extra * (1.0 + 0.22 * stress));
            bull_extra = std::max(0.80, bull_extra * (1.0 - 0.12 * stress));
        } else if (fb.struct_trend[t] > 0.20) {
            bull_extra = std::min(1.20, bull_extra * 1.05);
            bear_extra = std::max(0.86, bear_extra * 0.95);
        }
        out.has_calibrated_vol = true;
        out.calibrated_vol_horizon = raw_vol_h * vol_scale;
        out.bull_band_mult = bull_extra;
        out.bear_band_mult = bear_extra;

        // 2. Economic Priors + Harvey-Liu Empirical Bayes with Causal TSMOM Floor
        const double vr_tilt = 0.04 * fb.vr_score[t];
        const double prior_mom = std::max(0.0, (0.06 * w_short + 0.14 * (1.0 - w_short)) + vr_tilt);
        const double prior_rev = std::max(0.0, (0.06 * w_short + 0.015 * (1.0 - w_short)) - vr_tilt);

        const double priors[2] = {prior_mom, prior_rev};
        const double mom_now = mom_at(t);
        const double f_now[2] = {mom_now, rev_at(t)};
        double post_ic[2] = {prior_mom, prior_rev};
        double w_js_arr[2] = {0.0, 0.0};
        double emp_ic_arr[2] = {0.0, 0.0};
        double shrunk_drift = 0.0;

        if (sw >= 12.0) {
            const double my = sy / sw;
            const double vy = std::max(1e-6, syy / sw - my * my);
            const double n_eff = sw / std::max(1.0, td * 0.45);

            for (int k = 0; k < 2; ++k) {
                const double mx = sx[k] / sw;
                const double vx = std::max(1e-6, sxx[k] / sw - mx * mx);
                const double cxy = sxy[k] / sw - mx * my;
                const double emp_ic = cxy / std::sqrt(vx * vy);
                emp_ic_arr[k] = emp_ic;
                const double t_stat = emp_ic * std::sqrt(std::max(1.0, n_eff - 2.0));
                const double w_js = (t_stat * t_stat) / (t_stat * t_stat + 4.5);
                w_js_arr[k] = w_js;
                const double floor_k = (k == 0) ? (0.55 * priors[0]) : 0.0;
                post_ic[k] = std::clamp(w_js * emp_ic + (1.0 - w_js) * priors[k], floor_k, 0.45);
            }

            // 3. Regime-Conditioned Causal Drift
            const double base_rp = (is_crypto || is_fx)
                ? 0.0
                : ((is_commodity ? 0.025 : 0.055) * std::pow(td / 21.0, 0.35));
            const double drift_w = n_eff / (n_eff + 22.0);
            double raw_drift = drift_w * std::clamp(my * 0.28, -0.14, 0.16) + (1.0 - drift_w) * base_rp;

            if (raw_drift > 0.0 && mom_now < -0.05) {
                raw_drift *= std::max(0.0, 1.0 + (mom_now + 0.05) / 0.18);
            } else if (raw_drift < 0.0 && mom_now > 0.15) {
                raw_drift *= std::max(0.0, 1.0 - (mom_now - 0.15) / 0.25);
            }
            shrunk_drift = raw_drift;
        } else {
            if (!is_crypto && !is_fx && mom_now > -0.15) {
                shrunk_drift = (is_commodity ? 0.025 : 0.055) * std::pow(td / 21.0, 0.35);
            }
        }

        // 4. Orthogonal Multi-Scale TSMOM + Proven-MR Signal Combination
        const double rev_proven = (emp_ic_arr[1] > 0.22 && emp_ic_arr[1] > emp_ic_arr[0] + 0.10) ? w_js_arr[1] : 0.0;
        const double mom_proven = (emp_ic_arr[0] > 0.15 && emp_ic_arr[0] > emp_ic_arr[1] + 0.05) ? w_js_arr[0] : 0.0;

        double mom_term = post_ic[0] * (1.8 * mom_now);
        const double rev_gate = (w_short < 0.5) ? (0.15 + 0.85 * rev_proven) : (0.45 + 0.55 * rev_proven);
        double rev_term = post_ic[1] * (1.6 * f_now[1]) * rev_gate;

        // Guard against catching falling knives in bear trends or shorting active uptrends
        if (rev_term > 0.0 && mom_now < -0.15) {
            rev_term *= (0.10 + 0.90 * rev_proven);
        }
        if (rev_term < 0.0 && mom_now > 0.10) {
            rev_term *= (0.15 + 0.85 * rev_proven);
        }

        double sig_term = 0.0;
        const double ic_sum = post_ic[0] + post_ic[1];
        if (ic_sum > 1e-6) {
            const double wm = post_ic[0] / ic_sum;
            const double wr = post_ic[1] / ic_sum;
            sig_term = (wm * mom_term + wr * rev_term) * (0.65 + 0.35 * std::max(rev_proven, mom_proven));
        }

        // 5. Volatility-spike breakdown risk adjustment
        double v_pen = 0.0;
        if (fb.vsp[t] > 0.15 && mom_now < -0.10) {
            v_pen = -0.08 * (fb.vsp[t] - 0.15);
        }

        const double mu_z = std::clamp(shrunk_drift + sig_term + v_pen, -0.55, 0.55);
        out.raw_tech_signal = std::clamp(std::tanh(4.0 * mu_z), -1.0, 1.0);
        // Scale back by 0.42 so forecast_for_trading_days' `0.42 * total_z` yields the calibrated horizon IR `mu_z`
        out.alpha_z = mu_z / 0.42;
        return out;
    }
};

} // namespace quant
