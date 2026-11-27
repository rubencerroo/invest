/* scores.h — scores fundamentales de fórmula cerrada.
 *
 * No son machine learning ni predicciones: son reglas publicadas, contrastadas
 * y baratísimas de calcular. Se implementan en la fase 1 justamente por eso.
 *
 * Cada uno responde a una pregunta distinta:
 *   Piotroski -> ¿esta empresa barata está mejorando o muriéndose?
 *   Altman    -> ¿riesgo de quiebra?
 *   Beneish   -> ¿huele a contabilidad manipulada?
 *   Greenblatt-> ¿está barata en relación a lo bien que emplea el capital? */
#ifndef INVEST_SCORES_H
#define INVEST_SCORES_H

#include <stdbool.h>
#include "fundamentals.h"

/* --- Piotroski F-Score (0-9). Piotroski (2000) --------------------------- */
typedef struct {
    int  score;          /* -1 si no hay datos suficientes */
    int  available;      /* criterios que se han podido evaluar */
    bool roa_pos, cfo_pos, roa_up, quality_accruals;   /* rentabilidad */
    bool leverage_down, current_up, no_dilution;       /* solvencia */
    bool margin_up, turnover_up;                       /* eficiencia */
} Piotroski;

/* Necesita el ejercicio actual y el anterior: 6 de los 9 criterios son
 * variaciones año contra año. */
void score_piotroski(const FinPeriod *cur, const FinPeriod *prev, Piotroski *out);

/* --- Altman Z-Score. Altman (1968) -------------------------------------- */
typedef struct {
    double z;
    double x1, x2, x3, x4, x5;
    const char *zone;    /* "segura" | "gris" | "riesgo" | "n/d" */
} Altman;

/* market_cap en la misma moneda que el balance. NO aplicar a bancos,
 * aseguradoras ni REITs: su estructura de balance rompe el modelo. */
void score_altman(const FinPeriod *p, double market_cap, Altman *out);

/* --- Beneish M-Score. Beneish (1999) ------------------------------------ */
typedef struct {
    double m;
    double dsri, gmi, aqi, sgi, depi, sgai, lvgi, tata;
    bool   flag;         /* m > -1.78: revisar a mano, NUNCA excluir en automático */
    int    available;    /* de 8 variables */
} Beneish;

void score_beneish(const FinPeriod *cur, const FinPeriod *prev, Beneish *out);

/* --- Magic Formula (Greenblatt) ----------------------------------------- */
typedef struct {
    double earnings_yield;   /* EBIT / EV */
    double roic;             /* aquí, el ROIC de fin_metrics */
} MagicFormula;

void score_magic_formula(const FinPeriod *p, const FinMetrics *m,
                         double enterprise_value, MagicFormula *out);

#endif
