#pragma once
// Written by tools/build_words.py from translations/*.json: do not edit by hand.
// The screen's words of every language the tile's option Language offers, in the order of LANGUAGES.

namespace esphome::journey_planner {

static constexpr int LANGUAGE_COUNT = 6;
static const char *const LANGUAGES[LANGUAGE_COUNT] = {"en", "nl", "de", "fr", "es", "it"};

struct Word {
  const char *key;
  const char *text[LANGUAGE_COUNT];
};

// Sorted by key.
static const Word WORDS[] = {
    {"arrive_head", {"Arrive {when}", "Aankomst {when}", "Ankunft {when}", "Arrivée {when}", "Llegada {when}", "Arrivo {when}"}},
    {"arrive_word", {"Arrive", "Aankomst", "Ankunft", "Arrivée", "Llegada", "Arrivo"}},
    {"bay", {"stop {track}", "halte {track}", "Steig {track}", "quai {track}", "parada {track}", "fermata {track}"}},
    {"bus", {"Bus", "Bus", "Bus", "Bus", "Autobús", "Autobus"}},
    {"change_route", {"Change", "Wijzig", "Ändern", "Modifier", "Cambiar", "Modifica"}},
    {"choose", {"Choose where from and where to", "Kies waarvandaan en waarheen", "Wähle Start und Ziel", "Choisissez le départ et l'arrivée", "Elige origen y destino", "Scegli partenza e arrivo"}},
    {"decimal_mark", {".", ",", ",", ",", ",", ","}},
    {"default_route", {"Default route", "Standaardroute", "Standardstrecke", "Trajet par défaut", "Ruta por defecto", "Percorso predefinito"}},
    {"depart_bay", {"Departs from stop {track}", "Vertrekt van halte {track}", "Abfahrt von Steig {track}", "Départ quai {track}", "Sale de la parada {track}", "Parte dalla fermata {track}"}},
    {"depart_track", {"Departs from platform {track}", "Vertrekt van spoor {track}", "Abfahrt von Gleis {track}", "Départ voie {track}", "Sale del andén {track}", "Parte dal binario {track}"}},
    {"done", {"Done", "Klaar", "Fertig", "OK", "Listo", "Fatto"}},
    {"duration", {"{h}h {m}m", "{h}u {m}m", "{h} Std. {m} Min.", "{h} h {m}", "{h} h {m} min", "{h} h {m} min"}},
    {"earlier", {"Earlier", "Eerder", "Früher", "Plus tôt", "Antes", "Prima"}},
    {"editor_route", {"The route set in the editor", "De route uit de editor", "Die Strecke aus dem Editor", "Le trajet de l'éditeur", "La ruta del editor", "Il percorso dell'editor"}},
    {"failed", {"The planner does not answer", "De planner antwoordt niet", "Der Planer antwortet nicht", "Le planificateur ne répond pas", "El planificador no responde", "Il pianificatore non risponde"}},
    {"ferry", {"Ferry", "Veerboot", "Fähre", "Ferry", "Ferry", "Traghetto"}},
    {"ferry_letter", {"F", "V", "F", "B", "F", "T"}},
    {"from_word", {"From", "Van", "Von", "De", "Desde", "Da"}},
    {"gone", {"This journey has left", "Deze reis is al vertrokken", "Diese Verbindung ist schon weg", "Ce trajet est déjà parti", "Este viaje ya ha salido", "Questo viaggio è già partito"}},
    {"hide_keys", {"Hide keys", "Verberg", "Ausblenden", "Masquer", "Ocultar", "Nascondi"}},
    {"hour_key", {"1h", "1u", "1 Std.", "1 h", "1 h", "1 h"}},
    {"in_minutes", {"in {n} min", "over {n} min", "in {n} Min.", "dans {n} min", "en {n} min", "tra {n} min"}},
    {"key_back", {"⌫", "⌫", "⌫", "⌫", "⌫", "⌫"}},
    {"late", {"+{n}", "+{n}", "+{n}", "+{n}", "+{n}", "+{n}"}},
    {"later", {"Later", "Later", "Später", "Plus tard", "Después", "Dopo"}},
    {"leave_head", {"Leave {when}", "Vertrek {when}", "Abfahrt {when}", "Départ {when}", "Salida {when}", "Partenza {when}"}},
    {"list_title", {"Next journeys", "Volgende reizen", "Nächste Verbindungen", "Prochains trajets", "Próximos viajes", "Prossimi viaggi"}},
    {"metro", {"Metro", "Metro", "U-Bahn", "Métro", "Metro", "Metro"}},
    {"metro_letter", {"M", "M", "U", "M", "M", "M"}},
    {"minutes", {"{n} min", "{n} min", "{n} Min.", "{n} min", "{n} min", "{n} min"}},
    {"months", {"Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec", "jan|feb|mrt|apr|mei|jun|jul|aug|sep|okt|nov|dec", "Jan|Feb|Mär|Apr|Mai|Jun|Jul|Aug|Sep|Okt|Nov|Dez", "janv|févr|mars|avr|mai|juin|juil|août|sept|oct|nov|déc", "ene|feb|mar|abr|may|jun|jul|ago|sep|oct|nov|dic", "gen|feb|mar|apr|mag|giu|lug|ago|set|ott|nov|dic"}},
    {"none", {"No journeys found", "Geen reizen gevonden", "Keine Verbindungen gefunden", "Aucun trajet trouvé", "No se encontraron viajes", "Nessun viaggio trovato"}},
    {"none_found", {"No stop found", "Geen halte gevonden", "Keine Haltestelle gefunden", "Aucun arrêt trouvé", "No se encontró ninguna parada", "Nessuna fermata trovata"}},
    {"now", {"now", "nu", "jetzt", "maint.", "ahora", "ora"}},
    {"now_word", {"Now", "Nu", "Jetzt", "Maintenant", "Ahora", "Adesso"}},
    {"ns_asking", {"Train: asking NS for the price…", "Trein: prijs wordt bij NS opgevraagd…", "Zug: Preis wird bei NS abgefragt…", "Train : prix demandé à NS…", "Tren: pidiendo el precio a NS…", "Treno: prezzo chiesto a NS…"}},
    {"ns_checking", {"NS prices: checking the connection…", "NS-prijzen: verbinding controleren…", "NS-Preise: Verbindung wird geprüft…", "Prix NS : vérification de la connexion…", "Precios NS: comprobando la conexión…", "Prezzi NS: verifica della connessione…"}},
    {"ns_connected", {"NS prices: connected", "NS-prijzen: verbonden", "NS-Preise: verbunden", "Prix NS : connecté", "Precios NS: conectado", "Prezzi NS: connesso"}},
    {"ns_failed", {"Train: NS does not answer ({why})", "Trein: NS antwoordt niet ({why})", "Zug: NS antwortet nicht ({why})", "Train : NS ne répond pas ({why})", "Tren: NS no responde ({why})", "Treno: NS non risponde ({why})"}},
    {"ns_no_key", {"NS prices: fill in the NS API key in the tile's options", "NS-prijzen: vul de NS API-sleutel in bij de tegelopties", "NS-Preise: NS-API-Schlüssel in den Kacheloptionen eintragen", "Prix NS : saisissez la clé API NS dans les options de la tuile", "Precios NS: pon la clave API de NS en las opciones del mosaico", "Prezzi NS: inserisci la chiave API NS nelle opzioni del riquadro"}},
    {"ns_no_price", {"Train: NS gives no price", "Trein: NS geeft geen prijs", "Zug: NS gibt keinen Preis", "Train : NS ne donne pas de prix", "Tren: NS no da precio", "Treno: NS non dà un prezzo"}},
    {"ns_no_station", {"Train: NS does not know {name}", "Trein: NS kent {name} niet", "Zug: NS kennt {name} nicht", "Train : NS ne connaît pas {name}", "Tren: NS no conoce {name}", "Treno: NS non conosce {name}"}},
    {"ns_status_failed", {"NS prices: no connection ({why})", "NS-prijzen: geen verbinding ({why})", "NS-Preise: keine Verbindung ({why})", "Prix NS : pas de connexion ({why})", "Precios NS: sin conexión ({why})", "Prezzi NS: nessuna connessione ({why})"}},
    {"old", {"These times may be old", "Deze tijden kunnen oud zijn", "Diese Zeiten sind vielleicht veraltet", "Ces horaires peuvent être anciens", "Estos horarios pueden estar desfasados", "Questi orari potrebbero essere vecchi"}},
    {"price", {"€{p}", "€ {p}", "{p} €", "{p} €", "{p} €", "€ {p}"}},
    {"price_line", {"Train: {price} (2nd class, full fare, NS)", "Trein: {price} (2e klas, vol tarief, NS)", "Zug: {price} (2. Klasse, voller Tarif, NS)", "Train : {price} (2e classe, plein tarif, NS)", "Tren: {price} (2ª clase, tarifa completa, NS)", "Treno: {price} (2ª classe, tariffa piena, NS)"}},
    {"price_rail", {"{price} train", "{price} trein", "{price} Zug", "{price} train", "{price} tren", "{price} treno"}},
    {"route_title", {"Route and time", "Route en vertrek", "Strecke und Zeit", "Trajet et heure", "Ruta y hora", "Percorso e ora"}},
    {"screen_route", {"Changed on this screen, until Default route", "Gewijzigd op dit scherm, tot Standaardroute", "Auf diesem Bildschirm geändert, bis Standardstrecke", "Modifié sur cet écran, jusqu'à Trajet par défaut", "Cambiado en esta pantalla, hasta Ruta por defecto", "Modificato su questo schermo, fino a Percorso predefinito"}},
    {"search_failed", {"The planner does not answer", "De planner antwoordt niet", "Der Planer antwortet nicht", "Le planificateur ne répond pas", "El planificador no responde", "Il pianificatore non risponde"}},
    {"searching", {"Searching…", "Zoeken…", "Suche…", "Recherche…", "Buscando…", "Ricerca…"}},
    {"show_keys", {"Keyboard", "Toetsenbord", "Tastatur", "Clavier", "Teclado", "Tastiera"}},
    {"space", {"space", "spatie", "Leerz.", "espace", "espacio", "spazio"}},
    {"swap", {"Swap", "Omwisselen", "Tauschen", "Inverser", "Invertir", "Inverti"}},
    {"tap_to_choose", {"Tap to choose", "Tik om te kiezen", "Zum Wählen tippen", "Touchez pour choisir", "Toca para elegir", "Tocca per scegliere"}},
    {"tile_name", {"Journeys", "Reizen", "Verbindungen", "Trajets", "Viajes", "Viaggi"}},
    {"to_word", {"To", "Naar", "Nach", "À", "Hasta", "A"}},
    {"today", {"Today", "Vandaag", "Heute", "Aujourd'hui", "Hoy", "Oggi"}},
    {"tomorrow", {"Tomorrow", "Morgen", "Morgen", "Demain", "Mañana", "Domani"}},
    {"too_large", {"This journey is too long for the planner's answer", "Deze reis is te lang voor het antwoord van de planner", "Diese Verbindung ist zu lang für die Antwort des Planers", "Ce trajet est trop long pour la réponse du planificateur", "Este viaje es demasiado largo para la respuesta del planificador", "Questo viaggio è troppo lungo per la risposta del pianificatore"}},
    {"towards", {"{line} towards {head}", "{line} richting {head}", "{line} Richtung {head}", "{line} direction {head}", "{line} dirección {head}", "{line} direzione {head}"}},
    {"track", {"platform {track}", "spoor {track}", "Gleis {track}", "voie {track}", "andén {track}", "binario {track}"}},
    {"train", {"Train", "Trein", "Zug", "Train", "Tren", "Treno"}},
    {"tram", {"Tram", "Tram", "Tram", "Tram", "Tranvía", "Tram"}},
    {"tram_letter", {"T", "T", "T", "T", "T", "T"}},
    {"transfer_wait", {"Transfer: {wait} wait", "Overstap: {wait} wachten", "Umstieg: {wait} warten", "Correspondance : {wait} d'attente", "Transbordo: {wait} de espera", "Cambio: {wait} di attesa"}},
    {"transfer_walk", {"Transfer: {walk} walk", "Overstap: {walk} lopen", "Umstieg: {walk} Fußweg", "Correspondance : {walk} à pied", "Transbordo: {walk} a pie", "Cambio: {walk} a piedi"}},
    {"transfer_walk_wait", {"Transfer: {walk} walk, {wait} wait", "Overstap: {walk} lopen, {wait} wachten", "Umstieg: {walk} Fußweg, {wait} warten", "Correspondance : {walk} à pied, {wait} d'attente", "Transbordo: {walk} a pie, {wait} de espera", "Cambio: {walk} a piedi, {wait} di attesa"}},
    {"transfers", {"1 transfer | {n} transfers", "1 overstap | {n} overstappen", "1 Umstieg | {n} Umstiege", "1 correspondance | {n} correspondances", "1 transbordo | {n} transbordos", "1 cambio | {n} cambi"}},
    {"type_more", {"Type two letters or more", "Typ twee letters of meer", "Mindestens zwei Buchstaben eingeben", "Tapez au moins deux lettres", "Escribe dos letras o más", "Scrivi almeno due lettere"}},
    {"wait", {"Wait {t}", "Wacht {t}", "Warten {t}", "Attente {t}", "Espera {t}", "Attesa {t}"}},
    {"waiting", {"Waiting for the planner", "Wachten op de planner", "Warte auf den Planer", "En attente du planificateur", "Esperando al planificador", "In attesa del pianificatore"}},
    {"walk_to", {"Walk to {stop}", "Lopen naar {stop}", "Fußweg nach {stop}", "À pied jusqu'à {stop}", "A pie hasta {stop}", "A piedi fino a {stop}"}},
    {"walking", {"Walk", "Lopen", "Fußweg", "À pied", "A pie", "A piedi"}},
    {"weekdays", {"Sun|Mon|Tue|Wed|Thu|Fri|Sat", "zo|ma|di|wo|do|vr|za", "So|Mo|Di|Mi|Do|Fr|Sa", "dim|lun|mar|mer|jeu|ven|sam", "dom|lun|mar|mié|jue|vie|sáb", "dom|lun|mar|mer|gio|ven|sab"}},
    {"when_word", {"Leave", "Vertrek", "Abfahrt", "Départ", "Salida", "Partenza"}},
};

}  // namespace esphome::journey_planner
