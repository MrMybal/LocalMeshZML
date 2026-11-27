# État de l'implémentation 0.14.2

Le schéma CyTools v1 est la base portable. Le SDK 0.14.2 est son implémentation
de référence. Ce fichier distingue ce qui fonctionne de ce qu'un backend doit fournir.

| Domaine | Livré et exécutable |
|---|---|
| Standard | JSON Schema 2020-12 versionné : Tool, paramètres, jobs, événements, ressources, workers, requêtes/réponses |
| Validation | Manifest, IDs/références, paramètres conditionnels, defaults, sorties ; métadonnées extensibles |
| Runtime | Handlers enregistrés, jobs async, priorités, états, progression, erreurs, annulation coopérative, délais queue/exécution |
| Clients | Jetons aléatoires persistés en empreinte, sessions, workspaces distincts, Owner/Shared/Global et filtrage des événements |
| Scheduler | Concurrence bornée, groupes d’exclusivité par opération, politiques de sérialisation, réservation atomique RAM/VRAM/disque/CPU, attente et libération |
| Ressources | Détection OS/CPU/RAM/disque, NVIDIA optionnel, estimation personnalisable, CanRun, observations persistées |
| Backends/modèles | Descripteurs, sélection, catalogues, contrôles de présence et compatibilité ; profils de ressources |
| Workers | Processus one-shot JSON, arrêt, tentative d'arrêt des descendants, détection de crash, relance, release |
| Downloads | HTTPS, partials persistants, pause/reprise, ETag/Range, SHA256/taille, verify/remove, cache lié à la source |
| Stockage | SQLite, historique des jobs, sessions/clients, settings d'identité, observations, récupération Interrupted |
| Transports | CyMCPSDK C++ 0.7.5, CLI JSON, JSONL, HTTP loopback à profils, MCP stdio, découverte via `/.well-known/cymcp` et pont vers le service partagé |
| Création de Tool | Générateur avec option --desktop, structure app/data/runtime, façade ImGui optionnelle, source du lanceur Windows, script Linux, tests et contrat de livraison |
| Options autonomes | Templates Dear ImGui : anglais par défaut, français, préférences persistantes et informations de licence ; intégration et traductions métier à finaliser dans chaque Tool |
| Diagnostics autonomes | Journal tournant, champ multiligne sélectionnable, copie intégrale, exceptions et événements authentifiés ; stderr des workers conservé dans leur workspace |
| Modèles locaux et exécution | Bibliothèque de références locales versionnée, profils par job, LoRA/intensités et sélections CPU/GPU selon les adaptateurs réellement déclarés ; aucune compatibilité universelle ni distillation générique |
| Visualisation de maillage | Option --desktop --mesh-viewer : panneau ImGui, rendu OpenGL/PBR, résultat automatique, caméra orbitale/libre, scènes et lumières ; dépendances graphiques confinées au Tool |
| Configurations de génération | Schéma JSON versionné, Save/Load, autosave facultative après soumission, exclusion des secrets et rejeu par le runtime ; callbacks explicites de formulaire dans le scaffold |
| Entrées locales automatiques | JobContext.import_input : chemin absolu ou relatif, copie privée bornée/annulable, provenance SHA256, nettoyage après arrêt du handler sur succès/échec/annulation, conservation explicite ; intégré à LocalMesh |
| Fichiers des tâches IA | Import commun automatique sur les champs déclarés des 19 Tools, bundles OBJ/GLTF, export explicite, purge de session/MCP/expiration après arrêt effectif, récupération au redémarrage |
| Interopérabilité | Client C# .NET 8 via contrat HTTP ; worker indépendant du SDK |
| Accès complet aux opérations | Onglet ImGui avancé pour tous les paramètres déclarés ; découverte MCP/CLI détaillée, estimation, backend/modèle, priorités/délais, schéma de job asynchrone et bibliothèque de modèles accessible par opérations |

## Limites explicites

- SDK de communication C++ et ABI C livrés ; le runtime métier des Tools reste Python. Pas de runtime Tool entièrement porté en C++, ni de SDK C# complet.
- Le scaffold desktop fournit une façade ImGui à finaliser dans le Tool. CyMCPHub se charge du scan des ports.
- Le Core ne fournit pas un updater GitHub universel : le contrat de livraison impose son implémentation dans le Tool, avec un exemple concret SPAR3D. Le scaffold ne prétend pas télécharger un modèle ou gérer une licence tout seul.
- Pas de scheduler distribué ni de limite OS matérielle ; les réservations sont locales
  au runtime et reposent sur les estimations. Le budget par défaut est capturé au démarrage.
- Chargement de modèle, partage réel des poids, offload, precision/quantization et
  multi-GPU réel nécessitent un backend ; les descriptors seuls ne les exécutent pas.
- Workers persistants avec handshake, heartbeat, pause/reprise, idle unload programmé
  et protocole de déchargement sont des points d'extension, pas simulés comme implémentés.
- Temporary/Job/Model n'ont rien de résident à libérer dans le worker one-shot.
- Les downloads génériques sont disponibles ; un adaptateur de catalogue/compte est
  requis pour l'authentification interactive et la gestion métier d'un dépôt de modèles.
- Le diagnostic des versions de dépendances, des drivers non NVIDIA et des instructions
  CPU requiert un provider. Des instructions CPU requises mais non vérifiées sont refusées.
- Pas de SSE/WebSocket, transport IPC natif, transfert distant de fichiers ni OAuth. MCP HTTP natif et le pont MCP stdio partagent le service local.
- Les événements sont bornés et non persistés ; historique de jobs et observations
  sont persistés. La rétention/purge de gros outputs reste à configurer dans le Tool.
- Annulation native coopérative. Un handler non coopératif garde sa réservation jusqu'à
  son arrêt ; le Core ne libère pas artificiellement son budget.
- Windows x64 testé localement. Les résultats Linux/macOS de la CI restent à exécuter.

Ces limites sont aussi indiquées dans les pages concernées. Les premiers Tools peuvent
déjà utiliser le runtime sans réimplémenter validation, jobs, sessions ou transports.

## Installation partagée (0.4.0)

Cache pip/HF/Torch configurable et cache SHA256 du DownloadManager, verrou interprocessus, référencement de CUDA Toolkit existant avec sélection par Tool et état CLI/MCP. Python et bibliothèques PyTorch restent privés. Aucun installateur CUDA automatique ni migration des poids existants. Voir SharedInstallation.md.

## Statut et groupes d'exclusivité (0.10.0)

GetRuntimeStatus tolère les adaptateurs sans attribut state et distingue les workers
actifs de ceux dont le statut est inconnu. Les groupes operations[].exclusiveGroups
sérialisent les opérations concernées dans le scheduler, entre backends et clients,
sans bloquer les opérations indépendantes. CanRun expose waitingForConcurrency.
Tests dédiés : API locale, MCP via HTTP, priorités, budgets, groupes multiples,
annulation différée, délais, erreurs et confidentialité des IDs de réservation.
Cette version ne fournit pas de verrou GPU global entre processus autonomes.

## CyTools_Subtitle 0.2.0 (2026-10-24)

Tool séparé dans Tools/CyTools_Subtitle : transcription locale Phonon-2/2.5 par fenêtres, sous-titres SRT/WebVTT/JSON, lecteur audio/vidéo ImGui, édition des timings et descriptions sonores par MCP. Inférences anglaise/française et vidéo MCP exécutées sur Windows CPU. Linux/macOS inconnus ; pas de séparation neuronale, traduction, diarisation ni GPU annoncés. Voir app/Docs/Validation.md et data/reports du Tool. Le contrat SDK reste 0.10.1.

CyTools_Subtitle 0.2.0 ajoute la correction bornée des durées de lecture et chevauchements, automatique à la génération et disponible par MCP/ImGui. Les mots et les cas rapides non résolus restent conservés et signalés.


## SDK 0.11.0 — communications natives

Voir NativeCommunication.md : les transports sont remplacés par CyMCPSDK 0.7.1,
sans changer le schéma 1, le protocole 1.0 ou les handlers des Tools. Les tests
utilisent un vrai client MCP, plusieurs identités et des schémas avec références.
Le wheel est désormais spécifique à la plateforme et inclut la bibliothèque native.
Les fichiers temporaires de la CLI sont purgés ; les exports sont explicites.
Aucune validation Linux/macOS ou de fournisseur IA n’est déduite des tests Windows.


## Profils MCP locaux — SDK 0.12.0

Lire [LocalAccess.md](LocalAccess.md). Intégrer CyMCPSDK au commit
`34d4bcae126bc83d1a2925b5047dac36e3d09d92` ou un descendant compatible vérifié.
Free est le choix initial sans jeton sur 127.0.0.1, avec toutes les opérations
enregistrées et validation conservée. Migrer les choix absents vers Free ; garder
les profils explicites Local contrôlé, Jeton seul et Protégé. Ne pas augmenter les
droits des clients CLI/embarqués ou des identités protégées lors de cette migration.
Le profil HTTP est une décision de l’hôte et les paramètres métier ne choisissent
jamais cette identité ou ce profil. Tester lecture/écriture sans jeton et refus de
Protégé sans jeton, puis les parcours CLI/chat existants, sans workflow GitHub.


## SDK 0.13.0 — client CyModelHub

Client C++ MIT optionnel intégré, thin bindings C/Python, contrats portables, opérations
model_hub_* opt-in, modèles complets/Fermion, résolution exacte et installations mutualisées.
Propositions de nettoyage de doublons vérifiées par SHA-256 avec confirmation et callbacks
du produit (déchargement, bascule persistée, corbeille). Aucune suppression automatique.
Le service GPL reste externe. Les loaders et interfaces des Tools existants doivent être
adaptés séparément lors de leur migration ; aucune inférence universelle n'est ajoutée.
Validation Windows x64 : 176 tests Core et 7 suites CTest Hub passent. Voir ModelHub.md.


## SDK 0.14.0 — enregistrement automatique au démarrage

Détecteur local du produit branché au service de cycle de vie du Core, synchronisation
en arrière-plan à Runtime.start, comparaison des chemins, inscription sur place,
réutilisation des contrats inchangés, états/erreurs par modèle et nouvelle tentative
si le Hub est indisponible. Opérations model_hub_sync et model_hub_sync_status.
Aucun changement des Tools existants dans cette livraison. Validation Windows x64 :
186 tests Core réussis, avec un vrai service Hub isolé ; Linux/macOS restent à tester.
