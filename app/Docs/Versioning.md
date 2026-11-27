# Versions et compatibilité

Trois versions indépendantes : schemaVersion entier (1), protocolVersion major.minor
(1.0), version métier de chaque Tool. La version du paquet SDK est 0.14.0 ; le schéma reste en version 1 et le protocole en 1.0.

Le parser conserve les métadonnées inconnues et refuse un major schema/protocol
incompatible. Les opérations et paramètres n'ont pas à accepter des champs inconnus :
un inputSchema fermé est recommandé. Les fichiers JSON Schema livrés sont la source
de vérité ; les scripts bootstrap_schemas/create_test_manifest servent à régénérer
la proposition initiale et doivent évoluer avec les contrats, jamais indépendamment.

Un changement de sens, de champ requis ou de type public nécessite une décision
explicite de compatibilité et des tests de fixtures. Les ajouts optionnels compatibles
peuvent être documentés sans remplacer les IDs d'opération déjà utilisés.

Les schémas utilisent Draft 2020-12 : [spécification officielle](https://json-schema.org/draft/2020-12).
Le choix d'un autre langage ne doit pas changer les unités, noms de champs, états,
erreurs ou garanties d'identité. Porter les fixtures et les tests du protocole.

## SDK 0.10.0

- Corrige `GetRuntimeStatus` pour les adaptateurs workers sans attribut `state` ; un statut
  non observable est compté dans `unknownWorkers`, sans erreur globale ni libération.
- Ajoute `operations[].exclusiveGroups` et `CanRun.waitingForConcurrency`.
- Les groupes suivent les priorités, budgets, délais et annulations du scheduler commun.
- Les manifestes sans groupes gardent leurs règles de concurrence. Le schéma 1 et le
  protocole 1.0 sont conservés ; la nouvelle garantie nécessite le SDK 0.10.0 ou ultérieur.

## SDK 0.10.1

Distribution MIT et notices de redistribution ; aucun changement du contrat JSON,
du protocole ou du comportement du runtime par rapport à 0.10.0.


## SDK 0.11.0

MCP, CLI de communication, HTTP, JSONL et SDK de communication natif passent par
CyMCPSDK C++ 0.7.1. Le runtime des Tools reste inchangé. Le wheel contient désormais
une bibliothèque native par plateforme ; les anciens points d’entrée Python sont
des bindings compatibles. `invoke` utilise une tâche temporaire et `--export-dir`
permet de conserver les résultats. Voir NativeCommunication.md pour la migration,
les dépendances C++ et les limites de validation.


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


## SDK 0.13.0 — optional shared models

New portable model-hub client contract, MIT native client pinned to CyModelHub
`3c69e5fd0b87d1e4640a6147d0120ff8c0d6a32e`, C++/C/Python bindings and opt-in
model_hub operations. Strict reuse, in-place registration, shared/idempotent installation,
complete models/Fermion and verified duplicate cleanup proposals. The external GPL service
is not bundled. Protocol 1.0, existing model-library configs and communication ABI 1 remain
compatible; new native symbols require rebuilding the Core 0.13 library. See ModelHub.md.


## SDK 0.14.0 — startup registration of detected local models

The host connects its existing detector with register_model_hub(local_models=...).
Runtime.start launches background synchronization: compare actual paths, register missing
models in place, reuse unchanged complete declarations and retry an unavailable Hub.
New model-discovery JSON contract, model_hub_sync/model_hub_sync_status operations,
and native models_add support. No weights are copied, downloaded or deleted at startup.
Runtime shutdown stops synchronization before releasing ownership. CyMCPSDK/Hub client
pins, schema 1, protocol 1.0 and communication ABI 1 remain compatible.

## SDK 0.14.2 — MCP endpoint discovery

CyMCPSDK 0.7.5 at `35d2d4fd85982d3d0ba278594e85fa37f325b4f2` adds
`GET /.well-known/cymcp` on the existing loopback HTTP server. Applications
using Core advertise their tool name, MCP path, server version and current token
requirement as soon as the server starts. Schema 1, protocol 1.0, C ABI 1,
the four stored access profiles and the portable `/v1` API remain compatible.
Upgrade the Python package and native runtime together.
