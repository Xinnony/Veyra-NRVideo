// SPDX-License-Identifier: GPL-3.0-only
#include "SpeakerGender.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <vector>

namespace veyra::ui::gender {
namespace {
// Lower case without accents, one character for one: "Hélène" and "HELENE"
// are the same name, and positions in both forms line up.
QString plain(const QString& s) {
    QString out = s.normalized(QString::NormalizationForm_C).toLower();
    for (auto& c : out) {
        if (c.unicode() < 0x80) continue;
        if (c == QChar(0x0153)) { c = u'o'; continue; } // œ: "soeur" in the lists
        const auto d = QString(c).normalized(QString::NormalizationForm_D);
        if (!d.isEmpty() && d[0].unicode() < 0x80) c = d[0];
    }
    return out;
}

QSet<QString> words(const char* list) {
    QSet<QString> set;
    for (const auto& w : QString::fromUtf8(list).split(u' ', Qt::SkipEmptyParts)) set.insert(plain(w));
    return set;
}

// Titles and family words, French, English, Spanish, Italian and German.
const char* const maleTitles =
    "monsieur m mr mister sir lord roi prince duc comte baron marquis empereur pere papa oncle frere grand-pere "
    "papy pepe homme garcon fils mari gars mec king father dad daddy uncle brother grandpa grandfather man boy son "
    "husband senor don herr signor padre hermano tio abuelo nonno zio sieur messire chevalier seigneur emperor";
const char* const femaleTitles =
    "madame mme mlle mademoiselle mrs ms miss lady dame reine princesse duchesse comtesse baronne marquise "
    "imperatrice mere maman tante soeur grand-mere mamie meme femme fille epouse queen mother mom mum mommy aunt "
    "sister grandma grandmother woman girl daughter wife senora senorita dona frau fraulein signora signorina "
    "madre hermana tia abuela nonna zia empress princess duchess countess baroness";

// Common first names. Names used for both (Alex, Sam, Camille in English,
// Andrea, Dominique, Claude, Jordan...) are left out on purpose.
const char* const maleNames =
    "thomas nicolas julien antoine pierre jean jacques michel philippe alain bernard patrick christophe frederic "
    "laurent stephane sebastien olivier david daniel eric francois louis lucas hugo gabriel arthur jules adam "
    "raphael leo paul nathan ethan noah liam tom theo maxime alexandre mathis matheo enzo clement baptiste quentin "
    "romain kevin vincent guillaume benjamin florian adrien damien jerome jeremy arnaud cedric franck fabrice gilles "
    "gerard henri henry marc marcel mathieu matthieu maurice pascal raymond rene roger serge sylvain thierry xavier "
    "yves yannick ludovic loic bruno didier emmanuel fabien gael gregory herve joel lionel mickael michael mike "
    "regis samuel simon tristan valentin victor william james john robert richard joseph charles christopher "
    "matthew anthony mark donald steven steve andrew joshua kenneth george brian edward ronald timothy jason "
    "jeffrey ryan jacob gary nicholas jonathan stephen larry justin scott brandon frank gregory alexander jack "
    "dennis jerry tyler aaron douglas peter zachary walter kyle harold carl keith gerald terry christian sean "
    "lawrence austin joe jesse albert bryan billy bruce willie dylan alan ralph roy juan wayne eugene logan randy "
    "russell philip bobby johnny bradley carlos jose miguel luis jorge pedro pablo diego javier sergio manuel "
    "antonio francisco rafael fernando ricardo alejandro andres mateo santiago sebastian matias marco luca "
    "giuseppe giovanni francesco lorenzo leonardo alessandro matteo riccardo davide federico stefano paolo roberto "
    "salvatore hans jurgen klaus wolfgang stefan uwe dieter helmut gunter karl heinz fritz otto kurt lukas felix "
    "jonas leon finn max moritz niklas tim dmitri ivan igor sergei vladimir alexei nikolai boris yuri viktor oleg "
    "mikhail hiroshi takeshi kenji akira haruto kaito mohamed mohammed mehdi karim youssef yassine ahmed ali omar "
    "hassan rachid samir sofiane amine bilal hamza ibrahim ismael nabil walid troy trevor travis chad brad cody "
    "derek dustin garrett jake jared luke marcus mason nathaniel oscar owen preston ross seth shane spencer todd "
    "trent wade wesley zack zach dave dan danny rick rob bob bill will jim jimmy tony tommy mickey nick ben jon "
    "josh matt greg jeff ken ted ed eddie frankie joey lenny louie ray stan vince walt arnold bernie clyde curtis "
    "earl elmer floyd franklin herman homer howard hugh leroy lloyd marvin melvin norman otis percy rex rufus "
    "stanley vernon wallace warren wilbur yusuf lamar dante darius andre jamal tyrone malik terrell deshawn "
    "marquis rocco vito sal paulie ruben hector raul ramon julio cesar emilio esteban ernesto gustavo ignacio "
    "joaquin mario martin octavio rodrigo salvador tomas niko roman brucie dutch hosea micah gilbert guy jeremie "
    "aurelien benoit bertrand charles-henri christian denis edouard emile etienne fernand gaston georges guy "
    "hubert jean-baptiste jean-claude jean-luc jean-marc jean-pierre lucien marius noel octave raoul remi robin "
    "timothee ugo yann youri axel bastien colin dorian elliot evan gaspard ilan jonathan kylian lenny "
    "marceau nolan oscar rayan robin sami tiago timeo victor wassim yanis";
const char* const femaleNames =
    "emma jade louise alice chloe lina lea rose anna mia julia ines ambre juliette manon zoe lena agathe eva sarah "
    "sara clara camille charlotte lucie marie anne sophie julie laura laure pauline mathilde marine elise elisa "
    "elodie emilie emily amelie aurelie celine nathalie isabelle sandrine valerie stephanie caroline christine "
    "catherine sylvie martine francoise monique nicole jacqueline brigitte veronique patricia sabine virginie "
    "audrey melanie margaux margot oceane lucia maria mary elizabeth elisabeth jessica jennifer ashley amanda "
    "samantha rachel rebecca hannah olivia ava isabella sophia abigail madison natalie grace victoria lily ellie "
    "zoey nora hailey aubrey scarlett aria layla penelope stella lucy violet aurora hazel claire clemence eleanor "
    "ellen helen helene irene joan joanne jane janet judy kate katherine kathryn karen kelly kimberly linda lisa "
    "lori megan melissa michelle nancy pamela ruth sandra sharon susan teresa therese tina wendy diana diane donna "
    "dorothy angela betty barbara carol cynthia deborah debra evelyn frances gloria heather joyce judith kathleen "
    "margaret martha mildred alicia alyssa carmen rosa ana lola sofia valentina camila gabriela daniela isabel "
    "elena paula marta alba carla giulia chiara francesca federica alessia martina greta anja anke birgit heidi "
    "ingrid katrin petra ursula yuki sakura hana mei aiko natasha olga svetlana tatiana anastasia irina nadia "
    "katya yasmine yasmina fatima aicha leila samira amira nina tess tessa abby mae ruby ivy iris luna maya "
    "chelsea tiffany brittany crystal vanessa monica erica erika veronica alexandra cassandra cassie bella ella "
    "eliza lizzie liz beth sue jenny jen meg molly holly polly peggy sally bonnie tracy stacy lacey becky debbie "
    "vicky nikki jill kayla kylie brianna sierra savannah autumn summer faith hope joy june april dolores "
    "esperanza guadalupe lupe marisol ximena valeria mariana renata tamara yolanda zelda lara laila sana noor "
    "priya dina gina flora cora vera mira kira zara mila nala maddie lilly elsa anya freya astrid sigrid solveig "
    "karin sylvia silvia josephine colette odette ginette yvette paulette georgette simone madeleine genevieve "
    "jeanne adele apolline capucine constance eugenie heloise maelle nolwenn gwen gwendoline cecile chantal "
    "danielle denise josiane lucienne marcelle mireille odile renee solange suzanne yvonne fanny noemie romane "
    "salome maeva anais emeline justine morgane ophelie coralie estelle laetitia karine delphine myriam nadine "
    "corinne florence gaelle joelle lydie marion nadege pascale perrine severine sonia carole wanda marge lois "
    "edith ethel agnes mabel maude maud gertrude beatrice elaine lorraine maureen colleen eileen kathy cathy "
    "shirley sheila phyllis rita lillian marilyn ann annie joanna johanna roxanne roxane jasmine yasmin "
    "priscilla rosalie melodie maggie harriet scarlet opal pearl daisy poppy willow sienna ada cleo nell nelly "
    "tracey maxine jolene darlene charlene arlene misty amber kendra alexa janelle jada aaliyah imani keisha "
    "latoya tanisha ebony shanice sadie tilly abigail mary-beth karen bonnie lea-rose lou-anne marie-claire "
    "marie-france marie-laure anne-marie anne-sophie";

const QSet<QString>& set(int which) {
    static const QSet<QString> sets[4] = {words(maleTitles), words(femaleTitles), words(maleNames), words(femaleNames)};
    return sets[which];
}

Gender firstName(const QString& w) {
    const bool male = set(2).contains(w), female = set(3).contains(w);
    if (male == female) return Unknown; // neither, or a name used for both
    return male ? Male : Female;
}

// Feminine and masculine forms of adjectives and past participles a speaker
// uses about themself ("je suis prête", "je suis venu").
const char* const femaleForms =
    "prete sure contente certaine seule prise morte venue partie perdue enceinte ravie sortie assise folle "
    "grande petite forte lente prudente surprise decue convaincue mise faite revenue descendue une toute belle "
    "nouvelle vieille bonne fiere chere premiere derniere heureuse amoureuse jalouse nerveuse serieuse curieuse "
    "furieuse genereuse dangereuse malheureuse paresseuse active naive vive attentive sportive gentille "
    "parisienne italienne americaine francaise anglaise allemande espagnole canadienne mexicaine inquiete "
    "complete discrete secrete muette blonde brune ronde sourde lourde chaude froide fatiguee";
const char* const maleForms =
    "pret content certain seul pris mort venu parti perdu ravi sorti assis fou grand petit fort lent prudent "
    "surpris decu convaincu mis fait revenu descendu un tout beau nouveau vieux bon fier cher premier dernier "
    "heureux amoureux jaloux nerveux serieux curieux furieux genereux dangereux malheureux paresseux actif naif "
    "vif attentif sportif gentil parisien italien americain francais anglais allemand espagnol canadien "
    "mexicain inquiet complet discret secret muet blond brun rond sourd lourd chaud froid";

// Words between "je suis" and the agreeing word that agree with nothing.
const QString filler = QStringLiteral(
    "(?:pas|plus|tres|trop|si|tellement|vraiment|toujours|deja|encore|bien|assez|juste|enfin|aussi|"
    "completement|totalement|un\\s+peu|presque|peut-etre|surement|souvent|jamais|parfois|vachement|super|hyper|"
    "carrement|absolument|plutot|franchement|sincerement|seulement|ici|la|maintenant|aujourd'hui)");
}

Gender ofName(const QString& name) {
    const auto parts = plain(name).split(QRegularExpression(QStringLiteral("[\\s.'\\x{2019},]+")), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return Unknown;
    for (const auto& w : parts) {
        if (set(0).contains(w)) return Male;
        if (set(1).contains(w)) return Female;
    }
    for (const auto& w : parts) {
        if (const auto g = firstName(w); g != Unknown) return g;
        // "Jean-Pierre", "Marie-Hélène": the first half decides.
        if (w.contains(u'-'))
            if (const auto g = firstName(w.section(u'-', 0, 0)); g != Unknown) return g;
    }
    // "La vendeuse", "Le garde".
    if (parts.size() >= 2) {
        if (parts.front() == u"la" || parts.front() == u"une") return Female;
        if (parts.front() == u"le" || parts.front() == u"un") return Male;
    }
    // Job and role words: policière, vendeuse, directrice, hôtesse; policier, serveur.
    const auto& last = parts.back();
    if (last.size() >= 5) {
        for (const auto* end : {"iere", "euse", "trice", "esse", "ienne", "enne"})
            if (last.endsWith(QLatin1String(end))) return Female;
        for (const auto* end : {"ier", "eur", "ien"})
            if (last.endsWith(QLatin1String(end))) return Male;
    }
    return Unknown;
}

Evidence ofLine(const QString& line) {
    static const QRegularExpression self(
        QStringLiteral("(?:^|[^\\p{L}'])(?:je\\s+(?:ne\\s+|n')?(?:me\\s+|m')?"
                       "(?:suis|serai|serais|etais|sens|sentais|reste|restais|deviens|devenais)"
                       "|j'(?:etais|ai\\s+ete|avais\\s+ete)|suis-je)"
                       "(?:\\s+") + filler + QStringLiteral(")*\\s+([\\p{L}]+(?:-[\\p{L}]+)?)"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QSet<QString> female = words(femaleForms), male = words(maleForms);
    // The accents are needed for "-é" and "-ée"; the lists and the regex are accent-free.
    auto text = line.normalized(QString::NormalizationForm_C).toLower();
    text.replace(QChar(0x2019), u'\'');
    const auto bare = plain(text);
    Evidence e;
    for (auto it = self.globalMatch(bare); it.hasNext();) {
        const auto m = it.next();
        const auto word = m.captured(1);
        const auto accented = text.mid(m.capturedStart(1), m.capturedLength(1));
        // "sûr" only with its accent: "sur" is "on" ("je suis sur le toit").
        if (accented == u"sûr") { e.male += 1.0; continue; }
        if (female.contains(word)) { e.female += word == u"une" || word == u"toute" ? 0.75 : 1.0; continue; }
        if (male.contains(word)) { e.male += word == u"un" || word == u"tout" ? 0.5 : 1.0; continue; }
        if (accented.endsWith(u"ée") || accented.endsWith(u"ées")) e.female += 1.0;
        else if (accented.endsWith(u"é") || accented.endsWith(u"és")) e.male += 1.0;
        else if (word.size() >= 5 && (word.endsWith(u"euse") || word.endsWith(u"ive") || word.endsWith(u"ienne") ||
                                      word.endsWith(u"trice"))) e.female += 1.0;
        else if (word.size() >= 4 && (word.endsWith(u"eux") || word.endsWith(u"if") || word.endsWith(u"ien") ||
                                      word.endsWith(u"teur"))) e.male += 1.0;
    }
    return e;
}

double pitchHz(const float* pcm, size_t samples, int sampleRate) {
    if (!pcm || sampleRate <= 0) return 0;
    const size_t frame = size_t(sampleRate) / 25;             // 40 ms
    const size_t hop = frame / 2;
    const size_t minLag = size_t(sampleRate) / 400;           // 400 Hz
    const size_t maxLag = size_t(sampleRate) / 70;            // 70 Hz
    if (samples < frame + maxLag) return 0;
    const size_t frames = (samples - frame - maxLag) / hop + 1;
    // Loud frames only: quiet ones are breath, room tone or music under the line.
    std::vector<double> energy(frames);
    double loudest = 0;
    for (size_t f = 0; f < frames; ++f) {
        double s = 0;
        for (size_t i = 0; i < frame; ++i) s += double(pcm[f * hop + i]) * pcm[f * hop + i];
        energy[f] = s / double(frame);
        loudest = std::max(loudest, energy[f]);
    }
    if (loudest < 1e-6) return 0;
    // At most ~150 frames are read, spread over the clip.
    const size_t step = std::max<size_t>(1, frames / 150);
    std::vector<double> found;
    std::vector<double> r(maxLag + 1);
    for (size_t f = 0; f < frames; f += step) {
        if (energy[f] < loudest * 0.05) continue;
        const float* x = pcm + f * hop;
        double best = 0;
        for (size_t lag = minLag; lag <= maxLag; ++lag) {
            double xy = 0, xx = 0, yy = 0;
            for (size_t i = 0; i < frame; ++i) {
                xy += double(x[i]) * x[i + lag];
                xx += double(x[i]) * x[i];
                yy += double(x[i + lag]) * x[i + lag];
            }
            r[lag] = xx > 0 && yy > 0 ? xy / std::sqrt(xx * yy) : 0;
            best = std::max(best, r[lag]);
        }
        if (best < 0.6) continue; // not voiced
        // The shortest period close to the best one: twice the period also matches.
        for (size_t lag = minLag; lag <= maxLag; ++lag) {
            const bool peak = (lag == minLag || r[lag] >= r[lag - 1]) && (lag == maxLag || r[lag] >= r[lag + 1]);
            if (peak && r[lag] >= best * 0.88) { found.push_back(double(sampleRate) / double(lag)); break; }
        }
    }
    if (found.size() < 6) return 0;
    std::ranges::nth_element(found, found.begin() + found.size() / 2);
    return found[found.size() / 2];
}

Evidence ofPitch(double hz) {
    Evidence e;
    if (hz <= 0) return e;
    if (hz < 145) e.male = 1.5;
    else if (hz < 160) e.male = 0.75;
    else if (hz > 190) e.female = 1.5;
    else if (hz > 175) e.female = 0.75;
    return e;
}
}
