#ifndef _FILEDESCRIPTORS_H_
#define _FILEDESCRIPTORS_H_

/**
 * Le budget de descripteurs du processus. Un appel en prend une dizaine, une
 * connexion de contrôle trois. Un nouvel appel est refusé tant qu'il en reste
 * encore pour l'API de contrôle : c'est par elle que les appels se terminent.
 */
namespace FileDescriptors
{
	//Porte la limite souple à la limite dure (systemd : 1024 -> 524288). Rend
	//la limite obtenue.
	unsigned long RaiseLimit();
	unsigned long Limit();
	//Descripteurs ouverts, 0 si /proc est illisible.
	unsigned long InUse();
	//Descripteurs qu'un nouvel appel ne peut pas prendre (défaut : 64).
	void SetReserve(unsigned long descriptors);
	//La réserve, bornée à la moitié de `limit`.
	unsigned long FitReserve(unsigned long reserve, unsigned long limit);
	//Reste-t-il de quoi ouvrir un appel sans toucher à la réserve ?
	bool HasRoomForCall();
}

#endif
